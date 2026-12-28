#pragma once

#include <rhi/qrhi.h>
#include <memory>

namespace EchoMusic
{
// The D3D11 backend can replay commands at endFrame. Even on the render
// thread a reset during recording must not invalidate a recorded handle.
// QRhi deletes immediately outside a frame. Never adopt borrowed QSG handles.
struct RhiResourceDeleter
{
    void operator()(QRhiResource *resource) const
    {
        resource->deleteLater();
    }
};

template <typename Resource> using RhiResourcePtr = std::unique_ptr<Resource, RhiResourceDeleter>;
} // namespace EchoMusic
