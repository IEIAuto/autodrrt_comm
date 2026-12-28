#ifndef AUTODRRT_COMM_EXPORT_HPP_
#define AUTODRRT_COMM_EXPORT_HPP_

#if defined(__GNUC__) || defined(__clang__)
#define AUTODRRT_API __attribute__((visibility("default")))
#else
#define AUTODRRT_API
#endif

#ifdef __cplusplus
extern "C" {
#endif
// Runtime link anchor ensuring the zero-copy allocator interposer is bound
// before libc in every publisher binary even under --as-needed linkers.
AUTODRRT_API void autodrrt_comm_sdk_init(void);
#ifdef __cplusplus
}
#endif

#endif  // AUTODRRT_COMM_EXPORT_HPP_
