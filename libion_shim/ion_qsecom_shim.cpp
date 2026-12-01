/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Legacy ION entry points for stock blobs built for the 4.19 kernel, such as
 * fingerprint TA clients and the audio calibration loader (libacdbloader.so).
 * Linux 5.15 has no /dev/ion, so allocations go to the
 * matching Qualcomm DMA-BUF heaps instead; the returned fds are dma-bufs,
 * which QSEECom and the audio calibration driver accept as before.
 */

#include <BufferAllocator/BufferAllocator.h>
#include <errno.h>
#include <fcntl.h>
#include <log/log.h>
#include <unistd.h>

#include <mutex>
#include <string>

#undef LOG_TAG
#define LOG_TAG "ion_qsecom_shim"

namespace {

// msm_ion.h bit numbers used by the 4.19 vendor blobs.
constexpr unsigned int kIonSecureHeap = 1u << 9;
constexpr unsigned int kIonSecureDisplayHeap = 1u << 10;
constexpr unsigned int kIonSecureCarveoutHeap = 1u << 14;
constexpr unsigned int kIonQsecomTaHeap = 1u << 19;
constexpr unsigned int kIonAdspHeap = 1u << 22;
constexpr unsigned int kIonSystemHeap = 1u << 25;
constexpr unsigned int kIonQsecomHeap = 1u << 27;
// ION buffers are uncached unless ION_FLAG_CACHED is set.
constexpr unsigned int kIonFlagCached = 1u << 0;
constexpr unsigned int kIonFlagCpPixel = 1u << 19;
constexpr unsigned int kIonFlagCpSecDisplay = 1u << 25;
constexpr unsigned int kIonFlagCpCameraPreview = 1u << 27;

BufferAllocator& Allocator() {
    static BufferAllocator allocator;
    return allocator;
}

std::string HeapForMask(unsigned int heap_mask, unsigned int flags) {
    if (heap_mask & kIonQsecomHeap) return "qcom,qseecom";
    if (heap_mask & kIonQsecomTaHeap) return "qcom,qseecom-ta";
    if (heap_mask & kIonAdspHeap) return "qcom,adsp";
    if (heap_mask & kIonSecureDisplayHeap) return "qcom,secure-display";
    if (heap_mask & kIonSecureCarveoutHeap) return "qcom,secure-cdsp";
    if (heap_mask & kIonSecureHeap)
        return (flags & (kIonFlagCpPixel | kIonFlagCpSecDisplay | kIonFlagCpCameraPreview))
                       ? "qcom,secure-pixel"
                       : "qcom,secure-non-pixel";
    // libacdbloader shares this calibration buffer with the ADSP without any
    // cache maintenance, so keep the uncached semantics it asked for.
    if (heap_mask & kIonSystemHeap)
        return (flags & kIonFlagCached) ? "qcom,system" : "qcom,system-uncached";
    return "system";
}

}  // namespace

// libion's ion_close() is close(), and the blobs use it to free buffer fds
// as well as the client fd (the Egis TA client frees each QSEECom buffer
// with ion_close(buf_fd)). So the "client" is a real fd and ion_close()
// closes whatever it is given.
extern "C" int ion_open() {
    int fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
    return fd < 0 ? -errno : fd;
}

extern "C" int ion_close(int fd) {
    return close(fd) ? -errno : 0;
}

extern "C" int ion_alloc_fd(int fd, size_t len, size_t align, unsigned int heap_mask,
                            unsigned int flags, int* handle_fd) {
    (void)align;
    if (fd < 0 || handle_fd == nullptr) return -EINVAL;

    static std::mutex lock;
    std::lock_guard<std::mutex> guard(lock);
    const std::string heap = HeapForMask(heap_mask, flags);
    int buf = Allocator().Alloc(heap, len);
    if (buf < 0) {
        ALOGE("%s: %zu bytes from %s (mask 0x%x) failed: %d", __func__, len, heap.c_str(),
              heap_mask, buf);
        return buf;
    }
    *handle_fd = buf;
    return 0;
}

extern "C" int ion_alloc(int fd, size_t len, size_t align, unsigned int heap_mask,
                         unsigned int flags, int* handle) {
    return ion_alloc_fd(fd, len, align, heap_mask, flags, handle);
}

extern "C" int ion_free(int fd, int handle) {
    (void)fd;
    return close(handle) ? -errno : 0;
}

extern "C" int ion_share(int fd, int handle, int* share_fd) {
    (void)fd;
    if (share_fd == nullptr) return -EINVAL;
    int dup_fd = fcntl(handle, F_DUPFD_CLOEXEC, 0);
    if (dup_fd < 0) return -errno;
    *share_fd = dup_fd;
    return 0;
}

extern "C" int ion_import(int fd, int share_fd, int* handle) {
    return ion_share(fd, share_fd, handle);
}

extern "C" int ion_is_legacy(int fd) {
    (void)fd;
    return 0;
}
