#pragma once

#include "gpu/gpu_device.h"
#include <memory>

namespace ac::gpu {

std::unique_ptr<IGpuDevice> createD3D12GpuDevice();

} // namespace ac::gpu
