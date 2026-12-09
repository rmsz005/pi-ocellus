// Unit tests for stamp.cpp. Run with `make test` (builds natively in Docker).
#include <cstdio>
#include <vector>

#include "stamp.h"

static int failures = 0;
#define CHECK(cond, ...)                                     \
	do {                                                 \
		if (!(cond)) {                               \
			std::printf("FAIL %s:%d: ", __FILE__, __LINE__); \
			std::printf(__VA_ARGS__);            \
			std::printf("\n");                   \
			failures++;                          \
		}                                            \
	} while (0)

int main()
{
	Corner c;
	CHECK(parseCorner("bottom-left", c) && c == Corner::BottomLeft, "bottom-left");
	CHECK(parseCorner("off", c) && c == Corner::Off, "off");
	CHECK(!parseCorner("middle", c), "unknown corner accepted");

	// One share of the picture everywhere: live (1088), frames (1210), photos (1936).
	CHECK(stampScale(1088) == 7 && stampScale(1210) == 8 && stampScale(1936) == 13 && stampScale(100) == 2, "stampScale %u %u %u",
	      stampScale(1088), stampScale(1210), stampScale(1936));

	// Every printable ASCII character draws (except space); anything else is '?'.
	{
		auto ink = [](const std::string &t) { unsigned n = 0; for (uint8_t p : renderStamp(t, 1).px) n += p == 2; return n; };
		unsigned blank = 0;
		for (char c = '!'; c <= '~'; c++)
			blank += ink(std::string(1, c)) == 0;
		CHECK(blank == 0, "%u printable characters draw nothing", blank);
		CHECK(ink(" ") == 0 && ink("\x01") == ink("?") && ink("\xe9") == ink("?"), "space blank, others as '?'");
	}

	const std::string text = "2026-10-02 01:31:07";
	StampMask m = renderStamp(text, 3);
	CHECK(m.width == text.size() * 18 + 3 && m.height == 27, "mask size %ux%u", m.width, m.height);
	unsigned fill = 0, outline = 0;
	for (uint8_t p : m.px)
		fill += p == 2, outline += p == 1;
	CHECK(fill > 0 && outline > fill / 2, "fill %u outline %u", fill, outline);
	// The space renders nothing at its own column centre.
	unsigned spaceX = 10 * 18 + 3 * 3 + 1;
	CHECK(m.px[size_t(13) * m.width + spaceX] == 0, "space is not blank");

	// Drawing touches only the chosen corner and leaves the rest of the frame alone.
	const unsigned W = 640, H = 480;
	std::vector<uint8_t> y(W * H, 100), u(W * H / 4, 90), v(W * H / 4, 170);
	YuvFrame f{ y.data(), u.data(), v.data(), W, H, W, W / 2 };
	drawStamp(f, m, Corner::BottomLeft, 16);
	unsigned changedTop = 0, changedBottomLeft = 0, white = 0;
	for (unsigned yy = 0; yy < H; yy++)
		for (unsigned xx = 0; xx < W; xx++) {
			uint8_t p = y[yy * W + xx];
			if (p == 100)
				continue;
			white += p == 235;
			if (yy < H / 2)
				changedTop++;
			else if (xx < m.width + 16)
				changedBottomLeft++;
		}
	CHECK(changedTop == 0 && changedBottomLeft == fill + outline && white == fill,
	      "drawn outside the corner: top %u, bottom-left %u, white %u", changedTop, changedBottomLeft, white);
	unsigned neutral = 0;
	for (unsigned i = 0; i < u.size(); i++)
		neutral += u[i] == 128 && v[i] == 128;
	CHECK(neutral > 0 && neutral < u.size() / 10, "chroma neutralised in %u blocks", neutral);

	// Off and too-small frames draw nothing.
	std::vector<uint8_t> y2(W * H, 100);
	f.y = y2.data();
	drawStamp(f, m, Corner::Off, 16);
	YuvFrame tiny{ y2.data(), u.data(), v.data(), 100, 20, W, W / 2 };
	drawStamp(tiny, m, Corner::TopRight, 4);
	bool untouched = true;
	for (uint8_t p : y2)
		untouched = untouched && p == 100;
	CHECK(untouched, "drew when it should not");

	std::printf(failures ? "%d test(s) FAILED\n" : "all stamp tests passed\n", failures);
	return failures ? 1 : 0;
}
