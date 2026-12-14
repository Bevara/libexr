/*
 *  HTJ2K (OpenEXR's "htj2k256", "htj2k32" and "lj2k" compressions) is
 *  implemented in OpenEXRCore on OpenJPH, C++ code that reports errors with
 *  exceptions. The player's side modules cannot catch C++ exceptions, so these
 *  two entry points replace it: defining them here keeps the linker from
 *  pulling the HTJ2K objects out of the library, and such files are refused
 *  with a message instead.
 */

#include <openexr.h>

struct _exr_decode_pipeline;
struct _exr_encode_pipeline;

exr_result_t internal_exr_undo_ht(struct _exr_decode_pipeline *decode,
                                  const void *compressed_data, uint64_t comp_buf_size,
                                  void *uncompressed_data, uint64_t uncompressed_size)
{
	(void)decode; (void)compressed_data; (void)comp_buf_size;
	(void)uncompressed_data; (void)uncompressed_size;
	return EXR_ERR_FEATURE_NOT_IMPLEMENTED;
}

exr_result_t internal_exr_apply_ht(struct _exr_encode_pipeline *encode)
{
	(void)encode;
	return EXR_ERR_FEATURE_NOT_IMPLEMENTED;
}

/*
 *  C library functions that OpenEXRCore links but that the solvers do not
 *  all export. Without these the module still loads, but the first call
 *  would fail. A native build of the decoder keeps its own C library.
 */
#ifdef __EMSCRIPTEN__

#include <errno.h>
#include <malloc.h>
#include <math.h>
#include <stddef.h>
#include <sys/types.h>

/* The B44 tables, built on first use. Computed in double and rounded: the
 * result is stored as a half, far coarser than either. */
float expf(float x)
{
	return (float)exp((double)x);
}

size_t strnlen(const char *s, size_t maxlen)
{
	size_t n = 0;
	while (n < maxlen && s[n])
		n++;
	return n;
}

/* zstd's shuffle buffer, released with free(). */
void *aligned_alloc(size_t alignment, size_t size)
{
	return memalign(alignment, size);
}

/* OpenEXRCore's file layer: never used, the filter reads from memory
 * through its own read callback. */
char *strerror(int errnum)
{
	(void)errnum;
	return (char *)"I/O error";
}

ssize_t pread(int fd, void *buf, size_t count, off_t offset)
{
	(void)fd; (void)buf; (void)count; (void)offset;
	errno = ENOSYS;
	return -1;
}

int rename(const char *oldpath, const char *newpath)
{
	(void)oldpath; (void)newpath;
	errno = ENOSYS;
	return -1;
}
#endif
