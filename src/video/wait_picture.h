// The picture a program shows in its window while it has nothing of its own
// to show yet: start-up, and the pipelines being compiled the first time
// (VkRenderer::show_wait). A dark ground, the game's mark in the middle
// and, under it, a line of text and a bar that fills up.
//
// (From NicoEngine's render/wait_picture.h, as Sega Rally 2's.) The mark is
// the game's own res/menu/logo.png (wait_mark_file), read once; without the
// file, no mark
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace nico {

// Where the mark is read from, before the first picture (default
// res/menu/logo.png; VC2 finds res/ beside the program)
void wait_mark_file(std::string path);

// w x h pixels as 0xAARRGGBB words, rows top to bottom. line: the text under
// the mark (null or empty: none). done: how much of the bar is filled, 0 to 1
// (negative: no bar)
std::vector<uint32_t> wait_picture(int w, int h, const char* line, float done);

// The same from its parts (wait_picture reads the mark and draws the text
// with Windows; the tests give their own): the mark's pixels as 0xAARRGGBB
// with an alpha of their own, and the text as how much of each pixel it
// covers, in a strip text_w wide and wait_text_rows(h) high that is laid
// centred under the mark. Either may be null
int wait_text_rows(int h);
std::vector<uint32_t> wait_compose(int w, int h, const uint32_t* mark, int mark_w, int mark_h, const uint8_t* text,
                                   int text_w, float done);

// A look at the window's messages, taking none of them (Windows): while the
// pipelines compile nobody reads them, and after five seconds Windows takes
// the window for hung ("Not responding", the picture whitened over). A look
// is enough for it; what is waiting stays for the owner's own loop. (Sega
// Rally 2's presenter does it in its show_wait; VC2's renderer has no
// windows.h of its own)
void wait_peek_messages();

// Where the line's strip starts, in a window w x h with a mark of that size
// (0 x 0: none). The spinner goes there when there is no line
int wait_line_top(int w, int h, int mark_w, int mark_h);

// The spinner, size x size pixels as premultiplied 0xAARRGGBB: a dim ring and
// an arc of it in the bar's blue, `turn` turns round (the whole part ignored)
std::vector<uint32_t> wait_spinner_frame(int size, float turn);

// The spinner going round under the mark while the program loads with no
// line to show (VkRenderer::show_wait): a small window of its own over the
// owner's, drawn by a thread of its own, since the owner's thread is busy.
// Shown only while the owner's window is in front. Nothing off Windows
class WaitSpinner {
public:
    WaitSpinner() = default;
    WaitSpinner(const WaitSpinner&) = delete;
    WaitSpinner& operator=(const WaitSpinner&) = delete;
    ~WaitSpinner();
    // on: going round over `owner` (an HWND); off: hidden, its thread kept
    void show(void* owner, bool on);
    // gone for good, its thread ended (the owner's own first picture)
    void stop();

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

}  // namespace nico
