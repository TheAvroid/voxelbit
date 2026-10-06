// ---------------------------------------------------------------------------
// clusters.h -- RTX Mega Geometry: the capability gate.
//
// WHAT CLUSTERS ARE FOR. v2 builds one bottom-level acceleration structure per
// resident chunk, and at startup that is 625 of them and most of a second of
// pure structure building -- the number the profile calls out as the thing
// averages hide, because it is paid in whichever frame a chunk happens to
// arrive in rather than spread over the second it took to earn.
//
// A CLUSTER (a CLAS) is a small, pre-built lump of triangles that the driver can
// assemble into a bottom-level structure far more cheaply than building one from
// loose triangles. Templates make it cheaper still: a shape that recurs -- and a
// voxel wood is nothing but recurring shapes -- is built once and instantiated.
// That is the streaming hitch, addressed at its cause.
//
// ---------------------------------------------------------------------------
// WHY THIS IS D3D12 AND NOT VULKAN, WHICH IS THE OPPOSITE OF THE NEURAL PATH.
//
// The Vulkan route was the obvious one: the driver exposes
// VK_NV_cluster_acceleration_structure at revision 4, and v2 already runs on
// Vulkan for cooperative vectors. It is also the expensive one. slang-gfx
// decides the device extensions and that extension is NOT in its list -- the
// strings in gfx.dll say so -- and gfx.dll is prebuilt, so the only way to get
// it enabled is for v2 to CREATE THE VULKAN DEVICE ITSELF and hand it over
// through Device::Desc::existingVulkanHandles. That means reproducing the
// twenty-odd extensions and feature chains slang-gfx would have enabled, and
// the failure mode for getting one wrong is "Falcor does not come up".
//
// NVAPI reaches the same hardware on D3D12 through a device that ALREADY
// EXISTS. NvAPI_D3D12_RaytracingMultiIndirectClusterOperation takes the
// ID3D12Device Falcor made and a command list Falcor recorded; nothing about
// device creation changes. The whole custom-device problem evaporates.
//
// The Vulkan door is still there if it is ever wanted -- the Device::Desc hook
// is written and unused -- but this is the cheap way in, and it lands clusters
// on the SAME backend as DLSS rather than on the one without it.
// ---------------------------------------------------------------------------
#pragma once

#include "Core/API/Buffer.h"
#include "Core/API/Device.h"
#include "Core/API/NativeHandleTraits.h"
#include "Core/API/RenderContext.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#if V2_HAS_NVAPI
// ORDER MATTERS. nvapi.h declares swapchain entry points in terms of
// IDXGISwapChain without declaring it, and gates its whole D3D12 section on
// __d3d12_h__ already being defined -- so both of these have to come first or
// the errors are a wall of "syntax error: identifier 'IDXGISwapChain'" from
// inside a header nobody here wrote.
#include <d3d12.h>
#include <dxgi1_4.h>
#include <nvapi.h>
#endif

namespace v2 {

class Clusters {
  public:
    bool init(const Falcor::ref<Falcor::Device> &device);

    bool available() const { return ready_; }
    bool hasPartitionedTlas() const { return ready_ && ptlas_; }
    const std::string &status() const { return status_; }

    // -------------------------------------------------------------------
    // HOW A CHUNK IS CUT INTO CLUSTERS, and why it costs nothing.
    //
    // A cluster is capped at 256 triangles and 256 vertices, which in general
    // makes partitioning a mesh a meshlet problem: group triangles so that the
    // vertices they share stay under the cap, which is a graph partition.
    //
    // v2's mesher makes that problem disappear. VoxMesh::addQuad pushes FOUR
    // FRESH VERTICES for every quad -- nothing is ever shared -- and emits
    // indices base+0,1,2 / base+0,2,3. So vertices and triangles run in
    // lockstep down the arrays, and any run of 64 consecutive quads is exactly
    // 256 vertices and 128 triangles: both caps hit exactly, no remapping, no
    // graph. Partitioning is a stride.
    //
    // It also makes the index buffer FREE. Cluster-local indices are the global
    // ones minus the cluster's vertex base, and since the base is always a
    // multiple of four the local pattern for the nth quad is 4n+0,1,2 /
    // 4n+0,2,3 regardless of which cluster it is in. Every cluster in the
    // engine therefore has BYTE-FOR-BYTE THE SAME index buffer -- 384 bytes,
    // built once, shared by all of them, and 8-bit because the largest index a
    // 64-quad cluster can name is 255.
    // -------------------------------------------------------------------
    static constexpr uint32_t kQuadsPerCluster = 64;
    static constexpr uint32_t kTrisPerCluster = kQuadsPerCluster * 2;   // 128
    static constexpr uint32_t kVertsPerCluster = kQuadsPerCluster * 4;  // 256

    // A built cluster BLAS. `address` goes straight into an instance desc --
    // RtInstanceDesc::accelerationStructure is a raw GPU virtual address, so
    // nothing here has to pretend to be a Falcor RtAccelerationStructure.
    struct ClusterBlas {
        Falcor::ref<Falcor::Buffer> clasStorage;  // the CLAS themselves
        Falcor::ref<Falcor::Buffer> blasStorage;  // the BLAS built from them
        uint64_t address = 0;
        uint32_t clusterCount = 0;
        bool valid() const { return address != 0; }
    };

    // -------------------------------------------------------------------
    // Triangles -> CLAS -> BLAS, recorded onto the context's command list.
    //
    // `verts` and `idx` are the chunk's already-uploaded buffers; `quadCount`
    // is its triangle count halved, which is what the mesher actually produced.
    // -------------------------------------------------------------------
    ClusterBlas build(Falcor::RenderContext *ctx, Falcor::Buffer *verts, uint32_t quadCount);

    // -------------------------------------------------------------------
    // Build one cluster BLAS out of a synthetic mesh and see whether an
    // address comes back.
    //
    // WHY THIS EXISTS. The capability query says the driver CAN do cluster
    // operations; it says nothing about whether the six structures this file
    // fills in are filled in correctly. Those are large, mostly-reserved, and
    // full of bitfields with documented maxima -- exactly the shape of API
    // where a wrong field is accepted silently and produces a BLAS that traces
    // nothing. So one is built, at startup, from a mesh whose shape is known,
    // before the renderer is allowed to depend on any of it.
    //
    // The mesh is laid out the way VoxMesh lays one out -- four unshared
    // vertices per quad, in order -- because that assumption is what the whole
    // partitioning rests on. Testing with anything else would prove the wrong
    // thing.
    // -------------------------------------------------------------------
    bool selfTest(Falcor::RenderContext *ctx);

    uint32_t selfTestClusters() const { return selfTestClusters_; }
    const std::string &bisectNote() const { return bisectNote_; }
    const std::string &buildNote() const { return buildNote_; }
    void setBisect(bool b) { bisect_ = b; }

  private:
    uint32_t selfTestClusters_ = 0;
    bool bisect_ = false;
    std::string buildNote_ = "not run";
    std::string bisectNote_ = "not run";
#if V2_HAS_NVAPI
    static ID3D12GraphicsCommandList *nativeCmdList(Falcor::RenderContext *ctx) {
        return ctx->getLowLevelData()->getCommandBufferNativeHandle().as<ID3D12GraphicsCommandList *>();
    }

    // ---------------------------------------------------------------------
    // The one index buffer every cluster in the engine shares.
    //
    // 64 quads, 8-bit, 384 bytes: {4n, 4n+1, 4n+2, 4n, 4n+2, 4n+3} for n in
    // 0..63. See the note on partitioning above for why this is the same bytes
    // for every cluster -- and why 255 is the largest value it can ever hold,
    // which is what makes 8-bit indices legal rather than merely tempting.
    // ---------------------------------------------------------------------
    bool ensureSharedIndices() {
        if (sharedIdx_) return true;
        std::vector<uint8_t> idx;
        idx.reserve(kQuadsPerCluster * 6);
        for (uint32_t n = 0; n < kQuadsPerCluster; ++n) {
            const uint8_t b = uint8_t(n * 4);
            idx.push_back(b);
            idx.push_back(uint8_t(b + 1));
            idx.push_back(uint8_t(b + 2));
            idx.push_back(b);
            idx.push_back(uint8_t(b + 2));
            idx.push_back(uint8_t(b + 3));
        }
        sharedIdx_ = device_->createBuffer(idx.size(), Falcor::ResourceBindFlags::ShaderResource,
                                           Falcor::MemoryType::DeviceLocal, idx.data());
        if (!sharedIdx_) return false;
        sharedIdx_->setName("v2::clusterIndices");
        return true;
    }

    Falcor::ref<Falcor::Buffer> upload(const void *data, size_t bytes, const char *name) {
        auto b = device_->createBuffer(bytes, Falcor::ResourceBindFlags::ShaderResource,
                                       Falcor::MemoryType::DeviceLocal, data);
        if (b) b->setName(name);
        return b;
    }

    bool requirements(const NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_INPUTS &in,
                      NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_REQUIREMENTS_INFO &out) {
        ID3D12Device5 *dev5 = nullptr;
        ID3D12Device *d3d = device_->getNativeHandle().as<ID3D12Device *>();
        if (!d3d || FAILED(d3d->QueryInterface(IID_PPV_ARGS(&dev5)))) return false;
        NVAPI_GET_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_REQUIREMENTS_INFO_PARAMS p = {};
        p.version = NVAPI_GET_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_REQUIREMENTS_INFO_PARAMS_VER;
        p.pInput = &in;
        p.pInfo = &out;
        const NvAPI_Status st =
            NvAPI_D3D12_GetRaytracingMultiIndirectClusterOperationRequirementsInfo(dev5, &p);
        dev5->Release();
        return st == NVAPI_OK;
    }

    // NVAPI wants a CommandList4 -- the DXR-era interface -- and Falcor hands
    // out the base one. Queried rather than cast: the base pointer really is a
    // CommandList4 on any device that got this far, but a reinterpret_cast
    // would be the same mistake NativeHandle::as<T> makes elsewhere in this
    // engine, and QueryInterface is the version that can say no.
    bool execute(ID3D12GraphicsCommandList *cmd,
                        const NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_DESC &desc) {
        ID3D12GraphicsCommandList4 *cmd4 = nullptr;
        if (!cmd || FAILED(cmd->QueryInterface(IID_PPV_ARGS(&cmd4)))) return false;
        NVAPI_RAYTRACING_EXECUTE_MULTI_INDIRECT_CLUSTER_OPERATION_PARAMS p = {};
        p.version = NVAPI_RAYTRACING_EXECUTE_MULTI_INDIRECT_CLUSTER_OPERATION_PARAMS_VER;
        p.pDesc = &desc;
        const NvAPI_Status st = NvAPI_D3D12_RaytracingExecuteMultiIndirectClusterOperation(cmd4, &p);
        cmd4->Release();
        lastNv_ = "NvAPI_Status " + std::to_string(int(st));
        return st == NVAPI_OK;
    }

    Falcor::ref<Falcor::Buffer> sharedIdx_;
    std::string lastNv_ = "no call made";
#endif

    Falcor::ref<Falcor::Device> device_;
    bool ready_ = false, clusters_ = false, ptlas_ = false;
    std::string status_ = "not initialised";
};

}  // namespace v2
