#pragma once
// A NAME ON THE NEXT GPU OPERATION, FOR THE CRASH REPORT (user 2026-11-13: "crashed again" -- V2_DRED's report said
// the game's list hung on its 5th of 6 BuildRaytracingAccelerationStructure ops in a re-base frame, and which of the
// five builds that was (ground mesh, chunk geometry, near trees refit / rebuild, far trees) it could not say).
// gpuMark puts a SetMarker string before an operation; D3D12's DRED keeps it as a breadcrumb CONTEXT, and
// platform/dred.h's report prints the last one before the operation that hung. Only when V2_DRED is set, D3D12 only.
#include <Falcor.h>
#include <d3d12.h>
#include <cstdlib>
#include <cwchar>

namespace v2 {
inline void gpuMark(Falcor::RenderContext *ctx, const wchar_t *what) {
    static const bool on = std::getenv("V2_DRED") && std::atoi(std::getenv("V2_DRED")) != 0;
    if (!on || !ctx || ctx->getDevice()->getType() != Falcor::Device::Type::D3D12) return;
    auto *c = ctx->getLowLevelData()->getCommandBufferNativeHandle().as<ID3D12GraphicsCommandList *>();
    if (c) c->SetMarker(0, what, UINT((std::wcslen(what) + 1) * sizeof(wchar_t)));
}
}  // namespace v2
