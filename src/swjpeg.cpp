#include "swjpeg.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <jpeglib.h>

YuvView YuvImage::view() const
{
	const uint8_t *y = data.data();
	const uint8_t *u = y + width * height;
	const uint8_t *v = u + (width / 2) * (height / 2);
	return { y, u, v, width, height, width, width / 2 };
}

namespace {

void downscalePlane(const uint8_t *src, unsigned srcStride, uint8_t *dst, unsigned dw, unsigned dh,
		    unsigned f)
{
	const unsigned area = f * f;
	for (unsigned y = 0; y < dh; y++) {
		for (unsigned x = 0; x < dw; x++) {
			unsigned sum = 0;
			for (unsigned j = 0; j < f; j++) {
				const uint8_t *row = src + (y * f + j) * srcStride + x * f;
				for (unsigned i = 0; i < f; i++)
					sum += row[i];
			}
			dst[y * dw + x] = sum / area;
		}
	}
}

} // namespace

YuvImage downscale(const YuvView &src, unsigned f)
{
	YuvImage out;
	// Keep dimensions even so the chroma planes stay exactly half size.
	out.width = (src.width / f) & ~1u;
	out.height = (src.height / f) & ~1u;
	const unsigned cw = out.width / 2, ch = out.height / 2;
	out.data.resize(out.width * out.height + 2 * cw * ch);
	uint8_t *y = out.data.data();
	downscalePlane(src.y, src.strideY, y, out.width, out.height, f);
	downscalePlane(src.u, src.strideUV, y + out.width * out.height, cw, ch, f);
	downscalePlane(src.v, src.strideUV, y + out.width * out.height + cw * ch, cw, ch, f);
	return out;
}

YuvImage copyImage(const YuvView &src)
{
	YuvImage out;
	out.width = src.width & ~1u;
	out.height = src.height & ~1u;
	const unsigned cw = out.width / 2, ch = out.height / 2;
	out.data.resize(out.width * out.height + 2 * cw * ch);
	uint8_t *d = out.data.data();
	for (unsigned r = 0; r < out.height; r++, d += out.width)
		memcpy(d, src.y + r * src.strideY, out.width);
	for (const uint8_t *plane : { src.u, src.v })
		for (unsigned r = 0; r < ch; r++, d += cw)
			memcpy(d, plane + r * src.strideUV, cw);
	return out;
}

bool swJpegEncode(const YuvView &img, int quality, std::vector<uint8_t> &out)
{
	jpeg_compress_struct cinfo;
	jpeg_error_mgr jerr;
	cinfo.err = jpeg_std_error(&jerr);
	jpeg_create_compress(&cinfo);

	unsigned char *buf = nullptr;
	unsigned long len = 0;
	jpeg_mem_dest(&cinfo, &buf, &len);

	cinfo.image_width = img.width;
	cinfo.image_height = img.height;
	cinfo.input_components = 3;
	cinfo.in_color_space = JCS_YCbCr;
	jpeg_set_defaults(&cinfo);
	jpeg_set_quality(&cinfo, quality, TRUE);
	cinfo.raw_data_in = TRUE; // feed the YUV420 planes directly, no colour conversion
	// The Zero's ARMv6 core has no SIMD for libjpeg-turbo; the integer fast DCT
	// is markedly quicker and indistinguishable at quality >= 90.
	cinfo.dct_method = JDCT_IFAST;
	cinfo.comp_info[0].h_samp_factor = 2;
	cinfo.comp_info[0].v_samp_factor = 2;
	cinfo.comp_info[1].h_samp_factor = cinfo.comp_info[1].v_samp_factor = 1;
	cinfo.comp_info[2].h_samp_factor = cinfo.comp_info[2].v_samp_factor = 1;
	jpeg_start_compress(&cinfo, TRUE);

	// raw_data_in consumes 16 luma rows (8 chroma rows) per call.
	JSAMPROW yRows[16], uRows[8], vRows[8];
	JSAMPARRAY planes[3] = { yRows, uRows, vRows };
	const unsigned lastY = img.height - 1, lastC = img.height / 2 - 1;
	while (cinfo.next_scanline < cinfo.image_height) {
		unsigned base = cinfo.next_scanline;
		for (unsigned i = 0; i < 16; i++) {
			unsigned r = base + i > lastY ? lastY : base + i; // repeat the last row as padding
			yRows[i] = const_cast<uint8_t *>(img.y + r * img.strideY);
		}
		for (unsigned i = 0; i < 8; i++) {
			unsigned r = base / 2 + i > lastC ? lastC : base / 2 + i;
			uRows[i] = const_cast<uint8_t *>(img.u + r * img.strideUV);
			vRows[i] = const_cast<uint8_t *>(img.v + r * img.strideUV);
		}
		jpeg_write_raw_data(&cinfo, planes, 16);
	}
	jpeg_finish_compress(&cinfo);
	out.assign(buf, buf + len);
	jpeg_destroy_compress(&cinfo);
	free(buf);
	return !out.empty();
}
