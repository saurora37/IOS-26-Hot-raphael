/* Subset of the SweetAccelerator v2 NativeAdreno ABI v1 wire layout (iokit/Kernel/arm/SweetGPUABI.h,
 * MIT), copied here so the Arcturus spike transport can be compiled without the kernel tree. */
#pragma once
#include <stdint.h>

enum {
    SWEET_ABI_VERSION = 1,
    SWEET_MAX_BUFFERS = 16,
    SWEET_MAX_BO_BYTES_SHIFT = 28,
    SWEET_METHOD_QUERY = 1,
    SWEET_METHOD_BO_ALLOC = 2,
    SWEET_METHOD_BO_MAP = 3,
    SWEET_METHOD_BO_FREE = 4,
    SWEET_METHOD_SUBMIT = 5,
    SWEET_METHOD_WAIT_FENCE = 6,
    SWEET_METHOD_GET_TIMESTAMP = 7,
    SWEET_METHOD_GET_STATUS = 8,
    SWEET_METHOD_SET_METADATA = 9,
    SWEET_METHOD_GET_METADATA = 10,
    SWEET_METHOD_CREATE_QUEUE = 11,
    SWEET_METHOD_CLOSE_QUEUE = 12,
    SWEET_METHOD_BO_CPU_MAP = 13,
    SWEET_METHOD_BO_CPU_UNMAP = 14,
    SWEET_METHOD_GET_DEVICE_INFO = 15,
    SWEET_METHOD_BO_IMPORT = 16,
};

struct SweetAbiParams {
    uint32_t abi_version;
    uint32_t input_bits;
    uint32_t output_bits;
    uint32_t flags;
    uint64_t max_bo_bytes;
};

struct SweetAbiBoAlloc {
    uint64_t bytes;
    uint32_t align_log2;
    uint32_t contiguous;
};

struct SweetAbiBoAllocReply {
    uint64_t handle;
};

struct SweetAbiBoImport {
    uint64_t address;
    uint64_t bytes;
};

struct SweetAbiBoMap {
    uint64_t handle;
    uint64_t iova;
    uint32_t permissions;
    uint32_t writeback;
    uint32_t shareability;
    uint32_t reserved;
};

struct SweetAbiBoMapReply {
    uint64_t iova;
};

struct SweetAbiBoFree {
    uint64_t handle;
};

struct SweetAbiSubmitBuffer {
    uint64_t handle;
    uint64_t iova;
    uint64_t bytes;
};

struct SweetAbiSubmit {
    uint32_t buffer_count;
    uint32_t reserved;
    uint64_t queue;
    uint64_t wait_fence;
    uint64_t wait_timeout_ns;
    SweetAbiSubmitBuffer buffers[SWEET_MAX_BUFFERS];
};

struct SweetAbiSubmitReply {
    uint64_t fence;
};

struct SweetAbiWaitFence {
    uint64_t fence;
    uint64_t timeout_ns;
};

struct SweetAbiTimestamp {
    uint64_t ticks;
};

struct SweetAbiBoCpuMap {
    uint64_t handle;
};

struct SweetAbiBoCpuMapReply {
    uint32_t token;
    uint32_t reserved;
    uint64_t bytes;
};

struct SweetAbiQueueReply {
    uint64_t queue;
};

struct SweetAbiStatus {
    uint64_t faults;
    uint64_t suspends;
};

struct SweetAbiDeviceInfo {
    uint32_t chip_id;
    uint32_t gmem_bytes;
    uint64_t gmem_base;
    uint64_t uche_trap_base;
    uint64_t va_start;
    uint64_t va_size;
    uint32_t highest_bank_bit;
    uint32_t ubwc_swizzle;
    uint32_t macrotile_mode;
    uint32_t ubwc_version;
    uint32_t flags;
    uint32_t reserved;
};

static_assert(sizeof(SweetAbiDeviceInfo) == 64, "device info layout");
static_assert(sizeof(SweetAbiParams) == 24, "params layout");
static_assert(sizeof(SweetAbiBoAlloc) == 16, "alloc layout");
static_assert(sizeof(SweetAbiBoMap) == 32, "map layout");
static_assert(sizeof(SweetAbiSubmitBuffer) == 24, "buffer layout");
static_assert(sizeof(SweetAbiSubmit) == 416, "submit layout");
static_assert(sizeof(SweetAbiWaitFence) == 16, "wait layout");
static_assert(sizeof(SweetAbiBoCpuMapReply) == 16, "cpu map reply layout");
