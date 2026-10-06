// ---------------------------------------------------------------------------
// clusters.cpp -- the BODIES of Clusters's longer methods.
//
// Declared in render/clusters.h, which keeps every member, every comment and every
// default argument -- read that first. tools/outline.py moved the bodies here
// on 2026-10-04 so that an edit to one recompiles this file, not the engine.
// ---------------------------------------------------------------------------
#include "render/clusters.h"

namespace v2 {

bool Clusters::init(const Falcor::ref<Falcor::Device> &device) {
    device_ = device;

#if !V2_HAS_NVAPI
    status_ = "built without NVAPI";
    return false;
#else
    // Ask the device what it is, not what its handle looks like -- the same
    // trap dlss.h fell into. NativeHandle::as<T> reinterprets rather than
    // checks, so on Vulkan a VkDevice arrives here as a perfectly non-null
    // ID3D12Device* and the first NVAPI call walks it through a D3D12
    // vtable.
    if (device_->getType() != Falcor::Device::Type::D3D12) {
        status_ = "not a D3D12 device (cluster operations here go through NVAPI)";
        return false;
    }
    ID3D12Device *d3d = device_->getNativeHandle().as<ID3D12Device *>();
    if (!d3d) {
        status_ = "no D3D12 device handle";
        return false;
    }

    // NVAPI is global and initialising it twice is harmless, but a FAILED
    // init is not: every entry point afterwards returns garbage rather than
    // an error, so this is checked rather than assumed.
    const NvAPI_Status ns = NvAPI_Initialize();
    if (ns != NVAPI_OK) {
        status_ = "NvAPI_Initialize failed (" + std::to_string(int(ns)) + ")";
        return false;
    }

    // THE DRIVER IS ASKED, not the GPU generation. Cluster operations are a
    // driver feature as much as a hardware one -- Ada can build clusters,
    // Blackwell accelerates the build in hardware -- and guessing from the
    // adapter name is how an engine ends up refusing to run on a card that
    // would have been fine.
    NVAPI_D3D12_RAYTRACING_CLUSTER_OPERATIONS_CAPS clusterCaps =
        NVAPI_D3D12_RAYTRACING_CLUSTER_OPERATIONS_CAP_NONE;
    if (NvAPI_D3D12_GetRaytracingCaps(d3d, NVAPI_D3D12_RAYTRACING_CAPS_TYPE_CLUSTER_OPERATIONS,
                                      &clusterCaps, sizeof(clusterCaps)) != NVAPI_OK) {
        status_ = "driver does not answer the cluster-operations capability query";
        return false;
    }

    // Partitioned TLAS is the other half of Mega Geometry: it lets the top
    // level be rebuilt in pieces instead of whole, which is what makes a
    // moving ring of chunks affordable. Queried separately because a driver
    // can have one and not the other, and clusters are useful alone.
    NVAPI_D3D12_RAYTRACING_PARTITIONED_TLAS_CAPS ptlasCaps =
        NVAPI_D3D12_RAYTRACING_PARTITIONED_TLAS_CAP_NONE;
    NvAPI_D3D12_GetRaytracingCaps(d3d, NVAPI_D3D12_RAYTRACING_CAPS_TYPE_PARTITIONED_TLAS,
                                  &ptlasCaps, sizeof(ptlasCaps));

    clusters_ = (clusterCaps & NVAPI_D3D12_RAYTRACING_CLUSTER_OPERATIONS_CAP_STANDARD) != 0;
    ptlas_ = (ptlasCaps & NVAPI_D3D12_RAYTRACING_PARTITIONED_TLAS_CAP_STANDARD) != 0;

    if (!clusters_) {
        status_ = "driver reports no cluster-operations support";
        return false;
    }

    ready_ = true;
    status_ = std::string("cluster operations available") +
              (ptlas_ ? ", partitioned TLAS too" : " (no partitioned TLAS)");
    return true;
#endif
}

auto Clusters::build(Falcor::RenderContext *ctx, Falcor::Buffer *verts, uint32_t quadCount) -> ClusterBlas {
    ClusterBlas out;
#if V2_HAS_NVAPI
    if (!ready_ || quadCount == 0 || !verts) return out;

    const uint32_t nClusters = (quadCount + kQuadsPerCluster - 1) / kQuadsPerCluster;
    out.clusterCount = nClusters;

    ID3D12GraphicsCommandList *cmd = nativeCmdList(ctx);
    if (!cmd) return out;
    if (!ensureSharedIndices()) return out;
    // THE SHARED INDEX BUFFER HAS TO BE TRANSITIONED TOO, every time.
    //
    // It is created once and reused by every cluster in the engine, which
    // made it easy to forget that it is still an input to this operation
    // like any other -- and the API states plainly that everything
    // indexBuffer points at must be in NON_PIXEL_SHADER_RESOURCE. Created
    // with initial data it starts in Common, and reading a Common resource
    // as a shader resource is undefined; on this driver it removes the
    // device. Falcor tracks the state, so this is a no-op after the first
    // call rather than a real barrier every build.
    ctx->resourceBarrier(sharedIdx_.get(), Falcor::Resource::State::NonPixelShader);

    // -- the per-cluster arguments -----------------------------------
    std::vector<NVAPI_D3D12_RAYTRACING_ACCELERATION_STRUCTURE_MULTI_INDIRECT_TRIANGLE_CLUSTER_ARGS>
        args(nClusters);
    const uint64_t vbase = verts->getGpuAddress();
    for (uint32_t c = 0; c < nClusters; ++c) {
        const uint32_t firstQuad = c * kQuadsPerCluster;
        const uint32_t quads = (quadCount - firstQuad < kQuadsPerCluster)
                                   ? (quadCount - firstQuad)
                                   : kQuadsPerCluster;
        auto &a = args[c];
        a = {};
        a.clusterId = c;
        a.clusterFlags = 0;
        a.triangleCount = quads * 2;
        a.vertexCount = quads * 4;
        a.positionTruncateBitCount = 0;
        a.indexFormat = NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_INDEX_FORMAT_8BIT;
        a.baseGeometryIndexAndFlags = 0;
        a.indexBufferStride = 0;  // zero means: use the index size
        a.vertexBufferStride = uint16_t(sizeof(float) * 3);
        // THE VERTEX BUFFER IS SLICED, NOT COPIED. Because the mesher never
        // shares a vertex, cluster c owns exactly the run starting at
        // firstQuad*4 -- so a cluster's vertex buffer is the chunk's own, at
        // an offset, and not one float is duplicated.
        a.vertexBuffer = vbase + uint64_t(firstQuad) * 4ull * (sizeof(float) * 3);
        a.indexBuffer = sharedIdx_->getGpuAddress();
    }
    auto argBuf = upload(args.data(), args.size() * sizeof(args[0]), "v2::clasArgs");

    // -- how much memory the driver wants for the CLAS ---------------
    NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_INPUTS in = {};
    in.maxArgCount = nClusters;
    in.flags = NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_FLAG_NONE;
    in.type =
        NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_TYPE_BUILD_CLAS_FROM_TRIANGLES;
    // EXPLICIT, NOT IMPLICIT, AND THE REASON IS EMPIRICAL.
    //
    // Implicit destinations -- driver packs the CLAS wherever it likes and
    // reports the addresses -- looked like the obvious choice: no CPU has to
    // know where anything went. The driver refuses it here with a bare
    // NvAPI_Status -1, while the SAME inputs and args in GET_SIZES mode
    // succeed, and every size and alignment checks out (17280 bytes of
    // result, 128 of scratch, everything 256-aligned). The documentation
    // also only ever describes GET_SIZES results as feeding EXPLICIT, which
    // suggests explicit is the path that is actually exercised.
    //
    // Explicit costs nothing here anyway. The requirements query returns a
    // PER-OBJECT maximum in this mode, so v2 can lay the CLAS out itself at
    // a fixed stride and hand over the addresses -- which it then already
    // knows, without the readback that implicit mode was supposed to avoid.
    in.mode = NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_MODE_EXPLICIT_DESTINATIONS;
    in.trianglesDesc.vertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
    in.trianglesDesc.maxGeometryIndexValue = 0;
    in.trianglesDesc.maxUniqueGeometryCountPerArg = 1;
    in.trianglesDesc.maxTriangleCountPerArg = kTrisPerCluster;
    in.trianglesDesc.maxVertexCountPerArg = kVertsPerCluster;
    in.trianglesDesc.maxTotalTriangleCount = quadCount * 2;
    in.trianglesDesc.maxTotalVertexCount = quadCount * 4;
    in.trianglesDesc.minPositionTruncateBitCount = 0;

    NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_REQUIREMENTS_INFO req = {};
    if (!requirements(in, req)) { buildNote_ = "CLAS requirements query refused"; return out; }

    // -- BISECTION: does the driver survive the SAFEST possible call? ---
    //
    // GET_SIZES is the one mode the documentation says may be handed null
    // vertex and index pointers -- it derives a conservative size from the
    // counts alone. So it exercises the inputs struct, the args stride, the
    // scratch and the result-size array, while touching NONE of the
    // per-cluster addresses.
    //
    // If this removes the device, the fault is in the operation inputs. If
    // it survives and the real build does not, the fault is in the
    // per-cluster args -- the vertex slices or the shared index buffer.
    // That is a two-way split of everything that could be wrong, for the
    // cost of one extra dispatch on a path that only runs in the self test.
    if (bisect_) {
        NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_INPUTS gin = in;
        gin.mode = NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_MODE_GET_SIZES;
        NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_REQUIREMENTS_INFO greq = {};
        if (!requirements(gin, greq)) {
            bisectNote_ = "GET_SIZES requirements query refused";
            return out;
        }
        auto gScratch = device_->createBuffer(greq.scratchDataSizeInBytes ? greq.scratchDataSizeInBytes : 1,
                                              Falcor::ResourceBindFlags::UnorderedAccess);
        auto gSizes = device_->createBuffer(uint64_t(nClusters) * 4,
                                            Falcor::ResourceBindFlags::UnorderedAccess);
        ctx->resourceBarrier(gScratch.get(), Falcor::Resource::State::UnorderedAccess);
        ctx->resourceBarrier(gSizes.get(), Falcor::Resource::State::UnorderedAccess);

        NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_DESC gdesc = {};
        gdesc.inputs = gin;
        gdesc.addressResolutionFlags = 0;
        gdesc.batchResultData = 0;
        gdesc.batchScratchData = gScratch->getGpuAddress();
        gdesc.resultSizeArray = {gSizes->getGpuAddress(), 4};
        gdesc.indirectArgArray = {argBuf->getGpuAddress(), sizeof(args[0])};
        gdesc.indirectArgCount = 0;
        if (!execute(cmd, gdesc)) {
            bisectNote_ = "GET_SIZES execute refused";
            return out;
        }
        ctx->submit(true);
        bisectNote_ = "GET_SIZES survived";
    }

    using Falcor::ResourceBindFlags;
    // Per-object in explicit mode, rounded up to the CLAS alignment so that
    // laying them end to end keeps every one of them legally placed.
    const uint64_t clasStride =
        ((req.resultDataMaxSizeInBytes + NVAPI_D3D12_RAYTRACING_CLAS_BYTE_ALIGNMENT - 1) /
         NVAPI_D3D12_RAYTRACING_CLAS_BYTE_ALIGNMENT) *
        NVAPI_D3D12_RAYTRACING_CLAS_BYTE_ALIGNMENT;
    out.clasStorage = device_->createBuffer(clasStride * nClusters ? clasStride * nClusters : 1,
                                            ResourceBindFlags::AccelerationStructure);
    auto clasScratch = device_->createBuffer(req.scratchDataSizeInBytes ? req.scratchDataSizeInBytes : 1,
                                             ResourceBindFlags::UnorderedAccess);
    auto clasSizes = device_->createBuffer(uint64_t(nClusters) * 4, ResourceBindFlags::UnorderedAccess);

    // v2 chooses where each CLAS goes, so the addresses are known here and
    // uploaded rather than reported back.
    std::vector<uint64_t> clasVAs(nClusters);
    for (uint32_t c = 0; c < nClusters; ++c)
        clasVAs[c] = out.clasStorage->getGpuAddress() + uint64_t(c) * clasStride;
    auto clasAddrs = upload(clasVAs.data(), clasVAs.size() * 8, "v2::clasAddrs");

    // The states the API demands, spelled out. It is handed raw addresses
    // and cannot know which resources they belong to, so nothing about
    // these transitions can be inferred -- exactly the trap recordBuild in
    // world.h documents for ordinary builds.
    // NO BARRIER ON THE ACCELERATION-STRUCTURE BUFFERS, deliberately.
    //
    // A D3D12 buffer used to hold an acceleration structure must be CREATED
    // in D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE and can
    // never be transitioned into or out of it. ResourceBindFlags::
    // AccelerationStructure is what arranges that, and world.h's own BLAS
    // pool relies on exactly the same thing -- it allocates from rawPool_
    // and never barriers the result either.
    //
    // Asking for the transition anyway is not a no-op: it is an illegal
    // barrier, and NVAPI refuses the whole operation with a bare
    // NvAPI_Status -1 rather than saying which field it disliked.
    ctx->resourceBarrier(argBuf.get(), Falcor::Resource::State::NonPixelShader);
    ctx->resourceBarrier(clasScratch.get(), Falcor::Resource::State::UnorderedAccess);
    ctx->resourceBarrier(clasAddrs.get(), Falcor::Resource::State::UnorderedAccess);
    ctx->resourceBarrier(clasSizes.get(), Falcor::Resource::State::UnorderedAccess);

    NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_DESC desc = {};
    desc.inputs = in;
    desc.addressResolutionFlags = 0;
    desc.batchResultData = out.clasStorage->getGpuAddress();
    desc.batchScratchData = clasScratch->getGpuAddress();
    desc.destinationAddressArray = {clasAddrs->getGpuAddress(), 8};
    desc.resultSizeArray = {clasSizes->getGpuAddress(), 4};
    desc.indirectArgArray = {argBuf->getGpuAddress(), sizeof(args[0])};
    desc.indirectArgCount = 0;  // zero means: use maxArgCount
    if (!execute(cmd, desc)) {
        // The numbers, because four plausible causes all present as -1.
        char b[256];
        std::snprintf(b, sizeof(b),
                      "CLAS build refused (%s) result=%llu scratch=%llu "
                      "resultAlign=%llu scratchAlign=%llu argsAlign=%llu",
                      lastNv_.c_str(), (unsigned long long)req.resultDataMaxSizeInBytes,
                      (unsigned long long)req.scratchDataSizeInBytes,
                      (unsigned long long)(out.clasStorage->getGpuAddress() & 255ull),
                      (unsigned long long)(clasScratch->getGpuAddress() & 255ull),
                      (unsigned long long)(argBuf->getGpuAddress() & 255ull));
        buildNote_ = b;
        return out;
    }

    // The CLAS addresses are written by the operation above and read by the
    // one below, both on the GPU, so the second has to wait for the first.
    ctx->uavBarrier(clasAddrs.get());
    ctx->uavBarrier(out.clasStorage.get());

    // AND IT CHANGES ROLE. For the CLAS build this array was a destination
    // -- UNORDERED_ACCESS, written by the driver. For the BLAS build it is
    // an INPUT: blasArg.clusterVAs points at it and the operation reads it,
    // which the API requires to be NON_PIXEL_SHADER_RESOURCE. A UAV barrier
    // orders the write against the read but does not change the state, and
    // leaving it wrong is the same undefined read as above.
    ctx->resourceBarrier(clasAddrs.get(), Falcor::Resource::State::NonPixelShader);

    // -- and now one BLAS out of all those CLAS ----------------------
    NVAPI_D3D12_RAYTRACING_ACCELERATION_STRUCTURE_MULTI_INDIRECT_CLUSTER_ARGS blasArg = {};
    blasArg.clusterCount = nClusters;
    blasArg.reserved = 0;
    blasArg.clusterVAs = clasAddrs->getGpuAddress();
    auto blasArgBuf = upload(&blasArg, sizeof(blasArg), "v2::blasArgs");

    NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_INPUTS bin = {};
    bin.maxArgCount = 1;
    bin.flags = NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_FLAG_NONE;
    bin.type = NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_TYPE_BUILD_BLAS_FROM_CLAS;
    // EXPLICIT this time, and that is the whole reason the BLAS address is
    // knowable without a readback: v2 says where the result goes, so the
    // address that ends up in the instance desc is one it already had.
    // Implicit destinations would leave it on the GPU and force a stall to
    // learn a number we could simply have chosen.
    bin.mode = NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_MODE_EXPLICIT_DESTINATIONS;
    bin.clasDesc.maxTotalClasCount = nClusters;
    bin.clasDesc.maxClasCountPerArg = nClusters;

    NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_REQUIREMENTS_INFO breq = {};
    if (!requirements(bin, breq)) { buildNote_ = "BLAS requirements query refused"; return out; }

    out.blasStorage = device_->createBuffer(breq.resultDataMaxSizeInBytes ? breq.resultDataMaxSizeInBytes : 1,
                                            ResourceBindFlags::AccelerationStructure);
    auto blasScratch = device_->createBuffer(breq.scratchDataSizeInBytes ? breq.scratchDataSizeInBytes : 1,
                                             ResourceBindFlags::UnorderedAccess);
    const uint64_t blasVa = out.blasStorage->getGpuAddress();
    auto blasAddr = upload(&blasVa, sizeof(blasVa), "v2::blasAddr");
    auto blasSize = device_->createBuffer(4, ResourceBindFlags::UnorderedAccess);

    ctx->resourceBarrier(blasArgBuf.get(), Falcor::Resource::State::NonPixelShader);
    ctx->resourceBarrier(blasScratch.get(), Falcor::Resource::State::UnorderedAccess);
    ctx->resourceBarrier(blasAddr.get(), Falcor::Resource::State::UnorderedAccess);
    ctx->resourceBarrier(blasSize.get(), Falcor::Resource::State::UnorderedAccess);

    NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_DESC bdesc = {};
    bdesc.inputs = bin;
    bdesc.addressResolutionFlags = 0;
    bdesc.batchResultData = 0;  // ignored for explicit destinations
    bdesc.batchScratchData = blasScratch->getGpuAddress();
    bdesc.destinationAddressArray = {blasAddr->getGpuAddress(), 8};
    bdesc.resultSizeArray = {blasSize->getGpuAddress(), 4};
    bdesc.indirectArgArray = {blasArgBuf->getGpuAddress(), sizeof(blasArg)};
    bdesc.indirectArgCount = 0;
    if (!execute(cmd, bdesc)) { buildNote_ = "BLAS-from-CLAS build refused (" + lastNv_ + ")"; return out; }

    ctx->uavBarrier(out.blasStorage.get());
    out.address = blasVa;
#else
    (void)ctx;
    (void)verts;
    (void)quadCount;
#endif
    return out;
}

bool Clusters::selfTest(Falcor::RenderContext *ctx) {
#if V2_HAS_NVAPI
    if (!ready_) return false;

    // Two and a bit clusters' worth, so the partial last cluster -- the
    // case with a triangle count that is not the maximum -- is exercised
    // rather than assumed.
    const uint32_t quads = kQuadsPerCluster * 2 + 7;
    std::vector<float> pos;
    pos.reserve(quads * 4 * 3);
    for (uint32_t q = 0; q < quads; ++q) {
        const float x = float(q % 16), z = float(q / 16);
        const float v[4][3] = {{x, 0.f, z}, {x + 1.f, 0.f, z},
                               {x + 1.f, 0.f, z + 1.f}, {x, 0.f, z + 1.f}};
        for (int i = 0; i < 4; ++i)
            for (int k = 0; k < 3; ++k) pos.push_back(v[i][k]);
    }

    auto vb = device_->createBuffer(pos.size() * sizeof(float),
                                    Falcor::ResourceBindFlags::ShaderResource,
                                    Falcor::MemoryType::DeviceLocal, pos.data());
    if (!vb) {
        status_ += " -- self test could not allocate";
        return false;
    }
    ctx->resourceBarrier(vb.get(), Falcor::Resource::State::NonPixelShader);

    const ClusterBlas b = build(ctx, vb.get(), quads);
    // Submitted and waited on: the operations were recorded onto the
    // context's list and nothing has executed yet. Only correct because
    // this runs once, at startup, where a flush costs nothing.
    ctx->submit(true);

    if (!b.valid()) {
        status_ += " -- but the self test failed to produce a BLAS";
        return false;
    }
    selfTestClusters_ = b.clusterCount;
    return true;
#else
    (void)ctx;
    return false;
#endif
}

}  // namespace v2
