#pragma once
#include <cstdint>

namespace christmas {

// One 17 x 21 sprite for the mode picker and the sign-off.
template<class Paint>
inline void tree(Paint paint)
{
  static constexpr const char *rows[] = {
    "        *        ",
    "      **W**      ",
    "       ***       ",
    "       * *       ",
    "       lgg       ",
    "      llWgd      ",
    "      lgggd      ",
    "     lgggrgd     ",
    "    llrgg**gd    ",
    "   lgg***gggdd   ",
    "     *gggbgd     ",
    "    llgggggdd    ",
    "   ll**ggrggdd   ",
    "  lgWgg***gggdd  ",
    "    lggggg**d    ",
    "   llgbggggg*d   ",
    "  lggggg**grgdd  ",
    " lgrg***ggggWgdd ",
    "gg***gggggggggddd",
    "       ttt       ",
    "       ttt       "
  };
  for(int y=0;y<21;++y) for(int x=0;x<17;++x)
  {
    uint32_t rgb;
    switch(rows[y][x])
    {
      case '*': rgb=0xffce35; break;
      case 'W': rgb=0xfffee1; break;
      case 'l': rgb=0x77f4ad; break;
      case 'g': rgb=0x0bb477; break;
      case 'd': rgb=0x00634c; break;
      case 'r': rgb=0xff3549; break;
      case 'b': rgb=0x65dfff; break;
      case 't': rgb=0xbd6a36; break;
      default: continue;
    }
    paint(x,y,rgb);
  }
}
} // namespace christmas
