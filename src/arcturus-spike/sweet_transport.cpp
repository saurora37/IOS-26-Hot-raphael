// SweetAccelerator v2 transport for HakiOS Arcturus Engine (spike).
//
// Replaces the stock HakiosGPU IOKit transport: opens IOAcceleratorES as a v2 client (type 0x4147),
// speaks the NativeAdreno ABI v1 wire layout already served by SweetAccelerator, and maps the 12
// requests Arcturus uses onto it:
//   kGetParam(0x40)      -> Query / GetDeviceInfo / GetStatus / GetTimestamp
//   kGemNew(0x42)        -> BoAlloc + BoMap (client-picked IOVA inside the v2 window)
//   kGemInfo(0x43)       -> cached IOVA
//   kGemCpuPrep(0x44)    -> WaitFence on the last submitted fence (+ imported BO cache invalidate)
//   kGemCpuFini(0x45)    -> no-op
//   kGemSubmit(0x46)     -> Submit (batched to 16 IBs per call; 128 cmds max from Arcturus)
//   kWaitFence(0x47)     -> WaitFence
//   kSubmitQueueNew/Close(0x4a/0x4b) -> CreateQueue / CloseQueue (single Sweet ring)
//   kHakiosSurface(0x7e) -> IOSurfaceLookup + BoImport of the surface's page-aligned memory
//   kGemClose(0x09)      -> BoFree + release
//
// DIAGNOSTIC SPIKE ONLY. The production SweetMetal/Turnip route is untouched; this file is compiled into
// the arcturus-spike evaluation bundle, never into the release overlay.

#include <IOKit/IOKitLib.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOSurface/IOSurfaceRef.h>
#include <mach/mach.h>
#include <mach/mach_time.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include <unistd.h>

#include "arcturus-engine/gpu.hpp"
#include "sweet_gpu_abi.h"

namespace arcturus::engine {

namespace {

constexpr uint32_t kSweetOpenType = 0x4147;
constexpr uint32_t kSweetOpenDirect = 2;
constexpr uint32_t kSweetIllegalHandle = 0xffffffffu;
constexpr uint64_t kSweetPage = 0x4000;       // Arcturus's 16 KiB allocation granularity
constexpr size_t kSweetPageSize = 4096;

int errFromKern(kern_return_t r) {
    switch (r) {
    case KERN_SUCCESS: return 0;
    case kIOReturnNoMemory: return ENOMEM;
    case kIOReturnBadArgument: return EINVAL;
    case kIOReturnTimeout: return ETIMEDOUT;
    case kIOReturnBusy: return EBUSY;
    case kIOReturnNotFound: return ENOENT;
    case kIOReturnUnsupported: return ENOSYS;
    case kIOReturnNotReady: return EAGAIN;
    case kIOReturnNoResources: return ENOMEM;
    case kIOReturnVMError: return EFAULT;
    case kIOReturnNotPermitted: return EACCES;
    default: return EIO;
    }
}

inline uint64_t alignUp(uint64_t v, uint64_t a) { return (v + a - 1) & ~(a - 1); }
inline uint64_t alignDown(uint64_t v, uint64_t a) { return v & ~(a - 1); }

// The EL0 cache-maintenance path Sweet's ABI expects for imported (client-cacheable) IOSurface pages.
// SCTLR_EL1.UCI is set on the Sweet kernel (see 0115-flame-gpu-v2-client-turnip.patch).
void cacheCleanInvalidate(void* address, size_t bytes) {
    if (address == nullptr || bytes == 0) return;
    uintptr_t start = alignDown(reinterpret_cast<uintptr_t>(address), 64);
    uintptr_t end = alignUp(reinterpret_cast<uintptr_t>(address) + bytes, 64);
    for (uintptr_t p = start; p < end; p += 64) {
        __asm__ volatile("dc civac, %0" : : "r"(p) : "memory");
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

class SweetGpu final : public Transport {
public:
    SweetGpu(io_connect_t c, const SweetAbiDeviceInfo& info)
        : c_(c), info_(info) {
        if (info_.va_size == 0 || info_.va_start == 0) {
            // unreachable for the current Sweet board info; kept so a broken kernel fails loudly at open
            info_.va_start = 0x1000000000ULL;
            info_.va_size = 0x100000000ULL;
        }
        const uint64_t vaBase = alignUp(info_.va_start, kSweetPage);
        uint64_t vaEnd = alignDown(info_.va_start + info_.va_size, kSweetPage);
        if (vaEnd > vaBase) freeIova_.emplace(vaBase, vaEnd);
        mach_timebase_info(&timebase_);
    }

    ~SweetGpu() override {
        for (auto& kv : bos_) {
            BoState& st = kv.second;
            if (st.imported) {
                if (st.surface != nullptr) CFRelease(st.surface);
            } else {
                if (st.cpuMapped && st.cpu != nullptr) {
                    IOConnectUnmapMemory64(c_, st.cpuToken, mach_task_self(),
                                           static_cast<mach_vm_address_t>(reinterpret_cast<uintptr_t>(st.cpu)));
                }
                SweetAbiBoFree f{st.handle};
                structCall(SWEET_METHOD_BO_FREE, &f, sizeof(f), nullptr, 0);
            }
        }
        bos_.clear();
        if (c_ != 0) IOServiceClose(c_);
    }

    int call(uint32_t request, void* data, size_t size) override;

    void* map(uint32_t handle, uint64_t size) override {
        std::lock_guard<std::mutex> lock(mu_);
        auto it = bos_.find(handle);
        if (it == bos_.end()) return nullptr;
        BoState& st = it->second;
        if (st.imported) {
            // IOSurface's own process mapping: the pixels are at hostBase + surfaceInfo.offset.
            return st.host;
        }
        if (st.cpu != nullptr) return st.cpu;
        SweetAbiBoCpuMap in{st.handle};
        SweetAbiBoCpuMapReply reply{};
        if (structCall(SWEET_METHOD_BO_CPU_MAP, &in, sizeof(in), &reply, sizeof(reply)) != 0) {
            return nullptr;
        }
        mach_vm_address_t address = 0;
        mach_vm_size_t mappedSize = 0;
        kern_return_t r = IOConnectMapMemory64(c_, reply.token, mach_task_self(), &address, &mappedSize, kIOMapAnywhere);
        if (r != KERN_SUCCESS) {
            fprintf(stderr, "arcturus-sweet: map handle %u token %u failed %#x\n", handle, reply.token, unsigned(r));
            return nullptr;
        }
        if (size != 0 && mappedSize < size) {
            fprintf(stderr, "arcturus-sweet: map handle %u short: got %llu want %llu\n",
                    handle, (unsigned long long)mappedSize, (unsigned long long)size);
            IOConnectUnmapMemory64(c_, reply.token, mach_task_self(), address);
            return nullptr;
        }
        st.cpuToken = reply.token;
        st.cpuSize = mappedSize;
        st.cpuMapped = true;
        st.cpu = reinterpret_cast<void*>(static_cast<uintptr_t>(address));
        return st.cpu;
    }

    void unmap(uint32_t handle, void* address) override {
        std::lock_guard<std::mutex> lock(mu_);
        auto it = bos_.find(handle);
        if (it == bos_.end()) return;
        BoState& st = it->second;
        if (st.imported) return;   // the runtime owns the IOSurfaceRef mapping; no IOKit mapping was made
        if (st.cpuMapped && st.cpu != nullptr && (address == nullptr || address == st.cpu)) {
            IOConnectUnmapMemory64(c_, st.cpuToken, mach_task_self(),
                                   static_cast<mach_vm_address_t>(reinterpret_cast<uintptr_t>(st.cpu)));
            st.cpuMapped = false;
            st.cpu = nullptr;
        }
    }

    int64_t nowNs() override {
        return int64_t(mach_continuous_time() * timebase_.numer / timebase_.denom);
    }

private:
    struct BoState {
        uint64_t handle = 0;
        uint64_t size = 0;         // bytes mapped into GPU address space (Sweet BoMap size)
        uint64_t reserved = 0;     // IOVA span reserved (16 KiB rounded)
        uint64_t iova = 0;
        bool imported = false;

        bool cpuMapped = false;
        uint32_t cpuToken = 0;
        uint64_t cpuSize = 0;
        void* cpu = nullptr;

        // Imported IOSurface: hostBase is the page-aligned start of the imported range; hostLen covers it.
        void* host = nullptr;
        size_t hostLen = 0;
        bool hasSurface = false;
        uint32_t surfaceId = 0;
        IOSurfaceRef surface = nullptr;
        SurfaceInfo surfaceInfo{};
    };

    int structCall(uint32_t method, const void* in, size_t inSize, void* out, size_t outSize) {
        static const uint64_t kZero = 0;
        if (in == nullptr) {
            in = &kZero;
            inSize = 0;
        }
        uint8_t outScratch[sizeof(SweetAbiDeviceInfo)] = {};
        size_t cap = outSize;
        if (out == nullptr) {
            out = outScratch;
            cap = sizeof(outScratch);
        }
        if (cap < outSize) return EINVAL;
        kern_return_t r = IOConnectCallStructMethod(c_, method, in, inSize, out, &cap);
        if (r != KERN_SUCCESS) {
            int e = errFromKern(r);
            if (e != ENOSYS) {
                static int logged = 0;
                if (logged < 16) {
                    logged++;
                    fprintf(stderr, "arcturus-sweet: method %u failed: kern=%#x errno=%d in=%zu out=%zu\n",
                            method, unsigned(r), e, inSize, outSize);
                }
            }
            return e;
        }
        return 0;
    }

    uint64_t allocateIovaLocked(uint64_t bytes) {
        const uint64_t need = alignUp(bytes, kSweetPage);
        for (auto it = freeIova_.begin(); it != freeIova_.end(); ++it) {
            uint64_t start = alignUp(it->first, kSweetPage);
            uint64_t end = it->second;
            if (start + need < start || start + need > end) continue;
            uint64_t oldStart = it->first;
            freeIova_.erase(it);
            if (oldStart < start) freeIova_.emplace(oldStart, start);
            if (start + need < end) freeIova_.emplace(start + need, end);
            return start;
        }
        return 0;
    }

    void releaseIovaLocked(uint64_t iova, uint64_t reserved) {
        if (iova == 0 || reserved == 0) return;
        uint64_t start = iova, end = iova + reserved;
        auto next = freeIova_.lower_bound(start);
        if (next != freeIova_.begin()) {
            auto prev = std::prev(next);
            if (prev->second == start) {
                start = prev->first;
                freeIova_.erase(prev);
            }
        }
        next = freeIova_.lower_bound(start);
        if (next != freeIova_.end() && next->first == end) {
            end = next->second;
            freeIova_.erase(next);
        }
        freeIova_.emplace(start, end);
    }

    void queueImportedForFlushLocked(uint32_t handle) {
        for (uint32_t h : pendingImports_) {
            if (h == handle) return;
        }
        pendingImports_.push_back(handle);
    }

    void flushPendingImports() {
        std::vector<std::pair<void*, size_t>> ranges;
        {
            std::lock_guard<std::mutex> lock(mu_);
            for (uint32_t h : pendingImports_) {
                auto it = bos_.find(h);
                if (it != bos_.end() && it->second.imported && it->second.host != nullptr) {
                    ranges.emplace_back(it->second.host, it->second.hostLen);
                }
            }
            pendingImports_.clear();
        }
        for (auto& r : ranges) cacheCleanInvalidate(r.first, r.second);
    }

    int callLocked(uint32_t request, void* data, size_t size);

    io_connect_t c_;
    SweetAbiDeviceInfo info_;
    mach_timebase_info_data_t timebase_{};
    std::mutex mu_;
    std::map<uint32_t, BoState> bos_;
    std::unordered_map<uint32_t, uint32_t> surfaceHandles_;
    std::map<uint64_t, uint64_t> freeIova_;
    uint32_t lastFence_ = 0;
    std::vector<uint32_t> pendingImports_;
};

int SweetGpu::call(uint32_t request, void* data, size_t size) {
    if (request == kWaitFence || request == kGemCpuPrep) {
        // Blocking waits are done outside mu_ so queue-waiter threads do not serialize submits.
        if (request == kWaitFence) {
            if (data == nullptr || size != sizeof(MsmWaitFence)) return EINVAL;
            MsmWaitFence* w = static_cast<MsmWaitFence*>(data);
            int64_t deadlineNs = w->timeout.seconds * 1000000000LL + w->timeout.nanoseconds;
            int64_t now = nowNs();
            uint64_t timeout = deadlineNs > now ? uint64_t(deadlineNs - now) : 0;
            SweetAbiWaitFence in{w->fence, timeout};
            int e = structCall(SWEET_METHOD_WAIT_FENCE, &in, sizeof(in), nullptr, 0);
            if (e == 0) flushPendingImports();
            return e;
        }
        if (data == nullptr || size != sizeof(MsmGemCpuPrep)) return EINVAL;
        MsmGemCpuPrep* p = static_cast<MsmGemCpuPrep*>(data);
        uint32_t handle = p->handle;
        uint64_t fence = 0;
        {
            std::lock_guard<std::mutex> lock(mu_);
            fence = lastFence_;
        }
        if (fence != 0) {
            int64_t deadlineNs = p->timeout.seconds * 1000000000LL + p->timeout.nanoseconds;
            int64_t now = nowNs();
            uint64_t timeout = deadlineNs > now ? uint64_t(deadlineNs - now) : 0;
            SweetAbiWaitFence in{fence, timeout};
            int e = structCall(SWEET_METHOD_WAIT_FENCE, &in, sizeof(in), nullptr, 0);
            if (e != 0) return e;
        }
        std::pair<void*, size_t> range{nullptr, 0};
        {
            std::lock_guard<std::mutex> lock(mu_);
            auto it = bos_.find(handle);
            if (it != bos_.end() && it->second.imported && it->second.host != nullptr) {
                range = {it->second.host, it->second.hostLen};
            }
        }
        cacheCleanInvalidate(range.first, range.second);
        return 0;
    }
    std::lock_guard<std::mutex> lock(mu_);
    return callLocked(request, data, size);
}

int SweetGpu::callLocked(uint32_t request, void* data, size_t size) {
    switch (request) {
    case kGetParam: {
        if (data == nullptr || size != sizeof(MsmParam)) return EINVAL;
        MsmParam* p = static_cast<MsmParam*>(data);
        uint64_t v = 0;
        switch (p->param) {
        case kParamGpuId: v = 0; break;
        case kParamGmemSize: v = info_.gmem_bytes; break;
        case kParamChipId: v = info_.chip_id; break;
        case kParamMaxFreq: v = 675000000ULL; break;
        case kParamTimestamp: {
            SweetAbiTimestamp ts{};
            if (structCall(SWEET_METHOD_GET_TIMESTAMP, nullptr, 0, &ts, sizeof(ts)) != 0) return EIO;
            v = ts.ticks;
            break;
        }
        case kParamGmemBase: v = info_.gmem_base; break;
        case kParamPriorities: v = 1; break;
        case kParamPpPgtable: v = 0; break;
        case kParamFaults: {
            SweetAbiStatus st{};
            int e = structCall(SWEET_METHOD_GET_STATUS, nullptr, 0, &st, sizeof(st));
            if (e != 0) return e;
            v = st.faults;
            break;
        }
        case kParamSuspends: {
            SweetAbiStatus st{};
            int e = structCall(SWEET_METHOD_GET_STATUS, nullptr, 0, &st, sizeof(st));
            if (e != 0) return e;
            v = st.suspends;
            break;
        }
        case kParamHighestBankBit: v = info_.highest_bank_bit; break;
        case kParamRaytracing: v = 0; break;
        case kParamUbwcSwizzle: v = info_.ubwc_swizzle; break;
        case kParamMacrotileMode: v = info_.macrotile_mode; break;
        default: return EINVAL;
        }
        p->value = v;
        return 0;
    }

    case kGemNew: {
        if (data == nullptr || size != sizeof(MsmGemNew)) return EINVAL;
        MsmGemNew* n = static_cast<MsmGemNew*>(data);
        if (n->size == 0) return EINVAL;
        uint64_t bytes = alignDown(n->size, kSweetPage);
        if (bytes == 0 || bytes != n->size) {
            // Arcturus rounds to 16 KiB; Sweet only needs 4 KiB, but respect the caller's exact size here.
            bytes = alignUp(n->size, kSweetPageSize);
        }
        SweetAbiBoAlloc alloc{bytes, 12, 0};
        SweetAbiBoAllocReply reply{};
        int e = structCall(SWEET_METHOD_BO_ALLOC, &alloc, sizeof(alloc), &reply, sizeof(reply));
        if (e != 0) return e;
        uint64_t iova = allocateIovaLocked(bytes);
        if (iova == 0) {
            SweetAbiBoFree f{reply.handle};
            structCall(SWEET_METHOD_BO_FREE, &f, sizeof(f), nullptr, 0);
            return ENOMEM;
        }
        SweetAbiBoMap map{reply.handle, iova, 3, 0, 2, 0};
        SweetAbiBoMapReply mreply{};
        e = structCall(SWEET_METHOD_BO_MAP, &map, sizeof(map), &mreply, sizeof(mreply));
        if (e != 0) {
            SweetAbiBoFree f{reply.handle};
            structCall(SWEET_METHOD_BO_FREE, &f, sizeof(f), nullptr, 0);
            releaseIovaLocked(iova, alignUp(bytes, kSweetPage));
            return e;
        }
        BoState st;
        st.handle = reply.handle;
        st.size = bytes;
        st.reserved = alignUp(bytes, kSweetPage);
        st.iova = iova;
        st.imported = false;
        bos_.emplace(uint32_t(reply.handle), st);
        n->handle = uint32_t(reply.handle);
        return 0;
    }

    case kGemInfo: {
        if (data == nullptr || size != sizeof(MsmGemInfo)) return EINVAL;
        MsmGemInfo* i = static_cast<MsmGemInfo*>(data);
        auto it = bos_.find(i->handle);
        if (it == bos_.end()) return ENOENT;
        if (i->info == kInfoGetIova) i->value = it->second.iova;
        else if (i->info == kInfoGetOffset) i->value = 0;
        else return EINVAL;
        return 0;
    }

    case kGemCpuFini:
        return 0;

    case kGemSubmit: {
        if (data == nullptr || size != sizeof(MsmGemSubmit)) return EINVAL;
        MsmGemSubmit* s = static_cast<MsmGemSubmit*>(data);
        if (s->nr_cmds == 0 || s->nr_bos == 0 || s->bos == 0 || s->cmds == 0) return EINVAL;
        const MsmSubmitBo* bos = reinterpret_cast<const MsmSubmitBo*>(static_cast<uintptr_t>(s->bos));
        const MsmSubmitCmd* cmds = reinterpret_cast<const MsmSubmitCmd*>(static_cast<uintptr_t>(s->cmds));
        std::vector<SweetAbiSubmitBuffer> ibs;
        ibs.reserve(s->nr_cmds);
        for (uint32_t i = 0; i < s->nr_cmds; i++) {
            const MsmSubmitCmd& c = cmds[i];
            if (c.type != kSubmitCmdBuf || c.submit_idx >= s->nr_bos) return EINVAL;
            const MsmSubmitBo& b = bos[c.submit_idx];
            auto it = bos_.find(b.handle);
            if (it == bos_.end()) return ENOENT;
            const BoState& st = it->second;
            if (c.submit_offset > st.size || c.size > st.size - c.submit_offset) return EINVAL;
            if ((c.size & 3) || c.size == 0) return EINVAL;
            SweetAbiSubmitBuffer bb{};
            bb.handle = st.handle;
            bb.iova = b.presumed != 0 ? b.presumed + c.submit_offset : st.iova + c.submit_offset;
            bb.bytes = c.size;
            ibs.push_back(bb);
        }
        // Imported BOs: clean the CPU cache before the GPU reads them.
        for (uint32_t i = 0; i < s->nr_bos; i++) {
            auto it = bos_.find(bos[i].handle);
            if (it == bos_.end()) continue;
            const BoState& st = it->second;
            if (st.imported && st.host != nullptr) cacheCleanInvalidate(st.host, st.hostLen);
        }
        // Sweet accepts up to 16 IBs per Submit; Arcturus allows up to 128 runs in one submission.
        uint64_t finalFence = 0;
        for (size_t off = 0; off < ibs.size(); off += SWEET_MAX_BUFFERS) {
            size_t chunk = std::min<size_t>(SWEET_MAX_BUFFERS, ibs.size() - off);
            SweetAbiSubmit req{};
            req.buffer_count = uint32_t(chunk);
            req.queue = 1;
            req.wait_fence = 0;
            for (size_t i = 0; i < chunk; i++) {
                req.buffers[i] = ibs[off + i];
                auto it = bos_.find(uint32_t(req.buffers[i].handle));
                if (it != bos_.end() && it->second.imported) queueImportedForFlushLocked(uint32_t(it->second.handle));
            }
            SweetAbiSubmitReply rep{};
            int e = EBUSY;
            for (int tries = 0; tries < 200 && e == EBUSY; tries++) {
                e = structCall(SWEET_METHOD_SUBMIT, &req, sizeof(req), &rep, sizeof(rep));
                if (e == EBUSY) usleep(1000);
            }
            if (e != 0) return e;
            if (rep.fence == 0) return EAGAIN;
            finalFence = rep.fence;
        }
        if (finalFence == 0 || finalFence > 0xffffffffULL) return EIO;
        lastFence_ = uint32_t(finalFence);
        s->fence = lastFence_;
        return 0;
    }

    case kSubmitQueueNew: {
        if (data == nullptr || size != sizeof(MsmSubmitQueue)) return EINVAL;
        MsmSubmitQueue* q = static_cast<MsmSubmitQueue*>(data);
        SweetAbiQueueReply reply{};
        int e = structCall(SWEET_METHOD_CREATE_QUEUE, nullptr, 0, &reply, sizeof(reply));
        if (e != 0) return e;
        q->id = uint32_t(reply.queue ? reply.queue : 1);
        return 0;
    }

    case kSubmitQueueClose: {
        if (data == nullptr || size != sizeof(uint32_t)) return EINVAL;
        return 0;   // single ring: Sweet CloseQueue is a no-op too
    }

    case kHakiosSurface: {
        if (data == nullptr || size != sizeof(HakiosSurface)) return EINVAL;
        HakiosSurface* s = static_cast<HakiosSurface*>(data);
        auto known = surfaceHandles_.find(s->surface);
        if (known != surfaceHandles_.end()) {
            auto it = bos_.find(known->second);
            if (it != bos_.end()) {
                const BoState& st = it->second;
                s->handle = uint32_t(st.handle);
                s->size = st.surfaceInfo.size;
                s->offset = st.surfaceInfo.offset;
                s->rowBytes = st.surfaceInfo.rowBytes;
                s->width = st.surfaceInfo.width;
                s->height = st.surfaceInfo.height;
                s->pixelFormat = st.surfaceInfo.pixelFormat;
                s->planes = st.surfaceInfo.planes;
                return 0;
            }
            surfaceHandles_.erase(known);
        }
        IOSurfaceRef surf = IOSurfaceLookup(s->surface);
        if (surf == nullptr) return ENOENT;
        void* base = IOSurfaceGetBaseAddress(surf);
        size_t alloc = IOSurfaceGetAllocSize(surf);
        size_t rowBytes = IOSurfaceGetBytesPerRow(surf);
        size_t width = IOSurfaceGetWidth(surf);
        size_t height = IOSurfaceGetHeight(surf);
        uint32_t pixelFormat = uint32_t(IOSurfaceGetPixelFormat(surf));
        size_t planes = IOSurfaceGetPlaneCount(surf);
        if (base == nullptr || alloc == 0 || rowBytes == 0) {
            CFRelease(surf);
            return ENOTSUP;
        }
        uintptr_t raw = reinterpret_cast<uintptr_t>(base);
        uintptr_t alignedStart = alignDown(raw, kSweetPageSize);
        uint32_t shift = uint32_t(raw - alignedStart);
        uint64_t importBytes = alignUp(uint64_t(shift) + alloc, kSweetPageSize);
        auto describe = [&]() {
            s->offset = shift;
            s->rowBytes = uint32_t(rowBytes);
            s->width = uint32_t(width);
            s->height = uint32_t(height);
            s->pixelFormat = pixelFormat;
            s->planes = uint32_t(planes);
            s->size = importBytes;
        };
        if (s->handle == kSweetIllegalHandle) {   // kHakiosDescribe: description only
            describe();
            s->handle = 0;
            CFRelease(surf);
            return 0;
        }
        SweetAbiBoImport imp{uint64_t(alignedStart), importBytes};
        SweetAbiBoAllocReply reply{};
        int e = structCall(SWEET_METHOD_BO_IMPORT, &imp, sizeof(imp), &reply, sizeof(reply));
        if (e != 0) {
            CFRelease(surf);
            return e == EINVAL ? ENOTSUP : e;
        }
        uint64_t iova = allocateIovaLocked(importBytes);
        if (iova == 0) {
            SweetAbiBoFree f{reply.handle};
            structCall(SWEET_METHOD_BO_FREE, &f, sizeof(f), nullptr, 0);
            CFRelease(surf);
            return ENOMEM;
        }
        SweetAbiBoMap map{reply.handle, iova, 3, 0, 2, 0};
        SweetAbiBoMapReply mreply{};
        e = structCall(SWEET_METHOD_BO_MAP, &map, sizeof(map), &mreply, sizeof(mreply));
        if (e != 0) {
            SweetAbiBoFree f{reply.handle};
            structCall(SWEET_METHOD_BO_FREE, &f, sizeof(f), nullptr, 0);
            releaseIovaLocked(iova, alignUp(importBytes, kSweetPage));
            CFRelease(surf);
            return e;
        }
        BoState st;
        st.handle = reply.handle;
        st.size = importBytes;
        st.reserved = alignUp(importBytes, kSweetPage);
        st.iova = iova;
        st.imported = true;
        st.host = reinterpret_cast<void*>(alignedStart);
        st.hostLen = size_t(importBytes);
        st.hasSurface = true;
        st.surfaceId = s->surface;
        st.surface = surf;   // retained until kGemClose
        st.surfaceInfo.size = importBytes;
        st.surfaceInfo.offset = shift;
        st.surfaceInfo.rowBytes = uint32_t(rowBytes);
        st.surfaceInfo.width = uint32_t(width);
        st.surfaceInfo.height = uint32_t(height);
        st.surfaceInfo.pixelFormat = pixelFormat;
        st.surfaceInfo.planes = uint32_t(planes);
        bos_.emplace(uint32_t(reply.handle), st);
        surfaceHandles_[s->surface] = uint32_t(reply.handle);
        s->handle = uint32_t(reply.handle);
        describe();
        return 0;
    }

    case kGemClose: {
        if (data == nullptr || size != sizeof(DrmGemClose)) return EINVAL;
        DrmGemClose* c = static_cast<DrmGemClose*>(data);
        auto it = bos_.find(c->handle);
        if (it == bos_.end()) return 0;
        BoState st = it->second;
        bos_.erase(it);
        if (st.imported) {
            auto sh = surfaceHandles_.find(st.surfaceId);
            if (sh != surfaceHandles_.end() && sh->second == c->handle) surfaceHandles_.erase(sh);
            if (st.surface != nullptr) CFRelease(st.surface);
        } else {
            if (st.cpuMapped && st.cpu != nullptr) {
                IOConnectUnmapMemory64(c_, st.cpuToken, mach_task_self(),
                                       static_cast<mach_vm_address_t>(reinterpret_cast<uintptr_t>(st.cpu)));
            }
        }
        SweetAbiBoFree f{st.handle};
        structCall(SWEET_METHOD_BO_FREE, &f, sizeof(f), nullptr, 0);
        releaseIovaLocked(st.iova, st.reserved);
        return 0;
    }

    default:
        return ENOSYS;
    }
}

}  // namespace

std::unique_ptr<Transport> openKernelGpu(std::string* why) {
    io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("IOAcceleratorES"));
    if (service == 0) {
        *why = "no IOAcceleratorES service: SweetAccelerator is not started (is sweetmtl=1 / production GPU enabled?)";
        return nullptr;
    }
    io_connect_t conn = 0;
    kern_return_t r = IOServiceOpen(service, mach_task_self(), kSweetOpenType, &conn);
    if (r != KERN_SUCCESS) {
        r = IOServiceOpen(service, mach_task_self(), kSweetOpenDirect, &conn);
    }
    IOObjectRelease(service);
    if (r != KERN_SUCCESS) {
        *why = "IOAcceleratorES would not open as a Sweet v2 client: " + std::to_string(r);
        return nullptr;
    }

    static const uint64_t kZero = 0;
    SweetAbiParams params{};
    size_t osz = sizeof(params);
    r = IOConnectCallStructMethod(conn, SWEET_METHOD_QUERY, &kZero, 0, &params, &osz);
    if (r != KERN_SUCCESS) {
        IOServiceClose(conn);
        *why = "SweetAccelerator Query failed: " + std::to_string(r);
        return nullptr;
    }
    if (params.abi_version != SWEET_ABI_VERSION) {
        IOServiceClose(conn);
        *why = "SweetAccelerator ABI version " + std::to_string(params.abi_version) + ", expected 1";
        return nullptr;
    }
    SweetAbiDeviceInfo info{};
    osz = sizeof(info);
    r = IOConnectCallStructMethod(conn, SWEET_METHOD_GET_DEVICE_INFO, &kZero, 0, &info, &osz);
    if (r != KERN_SUCCESS) {
        IOServiceClose(conn);
        *why = "SweetAccelerator GetDeviceInfo failed: " + std::to_string(r);
        return nullptr;
    }
    fprintf(stderr,
            "arcturus-sweet: opened IOAcceleratorES v2: abi=%u chip=%#x gmem=%#x@%#llx window=%#llx+%#llx "
            "hbb=%u swizzle=%#x macrotile=%u ubwc=%u flags=%#x\n",
            params.abi_version, info.chip_id, info.gmem_bytes, (unsigned long long)info.gmem_base,
            (unsigned long long)info.va_start, (unsigned long long)info.va_size,
            info.highest_bank_bit, info.ubwc_swizzle, info.macrotile_mode, info.ubwc_version, info.flags);
    return std::unique_ptr<Transport>(new SweetGpu(conn, info));
}

}  // namespace arcturus::engine
