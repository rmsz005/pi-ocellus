// Resampling a YUV420 frame to an exact size, for the fixed-size preview
// (RFD 0014 in tintype): centre-crop to the target's aspect ratio, then
// area-average. Integer arithmetic only, cheap on the Pi Zero's ARMv6.
#pragma once

#include "swjpeg.h"

// Makes `dst` exactly dstW x dstH from the largest centred region of `src`
// with that aspect ratio. Never upscales: returns false (dst untouched) when
// src is smaller than the target in either dimension, or when a target
// dimension is zero or odd (YUV420 needs even sizes). The region's edges may
// fall between source pixels; edge pixels are weighted by their coverage.
bool resampleCentred(const YuvView &src, unsigned dstW, unsigned dstH, YuvImage &dst);
