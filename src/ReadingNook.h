#pragma once

#include <FreeInkUIDisplayTarget.h>
#include <array>

namespace readingNook {
namespace ui = freeink::ui;

// Pack the source art at compile time. The display samples the small 1-bit
// masks directly from flash at an integer scale, without a second canvas.
template <size_t H, size_t W>
struct Sprite {
  static constexpr size_t stride = (W - 1 + 7) / 8;
  std::array<uint8_t, H * stride> data{};

  constexpr Sprite(const char (&tiles)[H][W]) {
    for (size_t y = 0; y < H; ++y)
      for (size_t x = 0; x < W - 1; ++x)
        if (tiles[y][x] == '#') data[y * stride + x / 8] |= 0x80u >> (x % 8);
  }
  operator ui::BitmapRef() const { return {data.data(), W - 1, H, ui::BitmapFormat::BW1, true}; }
};

inline void stamp(ui::DisplayTarget& target, int16_t x, int16_t y, ui::BitmapRef art, int scale = 3) {
  target.bitmap({x, y, static_cast<int16_t>(art.width * scale), static_cast<int16_t>(art.height * scale)},
                art, ui::BitmapMode::Stretch);
}

inline constexpr char sparkTiles[][8] = {
    "   #", "   #", "  # #", "##   ##", "  # #", "   #", "   #",
};
inline constexpr Sprite spark(sparkTiles);

inline constexpr char heartTiles[][14] = {
    "  ###   ###", " ##### #####", "#############", "##  #########", "## ##########",
    "#############", " ###########", "  #########", "   #######", "    #####", "     ###", "      #",
};
inline constexpr Sprite heart(heartTiles);

inline constexpr char smileTiles[][14] = {
    "     ###", "   #######", "  ###   ###", " ###     ###", "###       ###", "##         ##",
};
inline constexpr Sprite smile(smileTiles);

inline constexpr char plantTiles[][20] = {
    "           ###", "          #  #", "   ####  #  #", "   #   # # #", "    ##  ###",
    "      ### #  ####", "        # ###   #", "         #   ###", "    ###########",
    "    #         #", "    ###########", "     #       #", "     #       #", "      #     #", "      #######",
};
inline constexpr Sprite plant(plantTiles);

inline constexpr char shelvesTiles[][38] = {
    " ##################################",
    "#                                  #",
    "####################################",
    "##                                ##",
    "##    ####                        ##",
    "## ###   ####    ##               ##",
    "## # #   #  #  ##  #              ##",
    "## # #####  # #     #             ##",
    "## ###   #  #  #     #            ##",
    "## # #   ####   #     #           ##",
    "## # #####  #    #   ##  ###########",
    "## ###   #  #     # #    #       ###",
    "## # #   #  #      #    ########## #",
    "## # #   #  #      ##   #       # ##",
    "####################################",
    "#                                  #",
    "####################################",
    "##                                ##",
    "##                                ##",
    "##                                ##",
    "##                                ##",
    "##                                ##",
    "##                                ##",
    "##                                ##",
    "##                                ##",
    "##                                ##",
    "####################################",
    "#                                  #",
    "####################################",
    " ##                              ##",
    " ##                              ##",
};
inline constexpr Sprite shelves(shelvesTiles);

inline constexpr char lampTiles[][30] = {
    "            ##", "        ##########", "       #          #", "       #  #    #  #",
    "      #   #    #   #", "      #   #    #   #", "     #   #      #   #",
    "     #   #      #   #", "    #    #      #    #", "    ##################",
    "        #  #  #  #", "        #   ##   #", "    #       ##   #   #",
    "   #        ##   #    #", "            ##  ###", "            ##   #",
};
inline constexpr Sprite lamp(lampTiles);

inline constexpr char chairTiles[][40] = {
    "       #######################",
    "     ##                       ##",
    "    #                           #",
    "   #    ###################      #",
    "   #   #                   #     #",
    "  #   #                     #    #",
    "  #   #                     #    #",
    "  #   #        #            #    #",
    "  #   #       ###           #    #",
    "  #   #        #            #    #",
    "  #   #                    #     #",
    "  #   #           #######  #     #",
    "  #   #          #      ###      #",
    "  #   #         #     ##   #     #",
    "  #   #        #    ##     #     #",
    " #####         #  ##      #  #####",
    "#     #         ##       #  #     #",
    "#     #  #################  #     #",
    "##    # #                 # #    ##",
    " #    ##                   ##    #",
    " #    #                     #    #",
    " #    #######################    #",
    " #    #                     #    #",
    " #    #######################    #",
    "  #                             #",
    "   #############################",
    "    ###                     ###",
    "    ##                       ##",
};
inline constexpr Sprite chair(chairTiles);

inline constexpr char spineTiles[][6] = {
    "####", "#  #", "####", "#  #", "#  #", "#  #", "####", "#  #", "####",
};
inline constexpr Sprite spine(spineTiles);


constexpr unsigned step = 300;

inline void draw(ui::DisplayTarget& target, unsigned tier, unsigned books) {
  const auto ink = ui::Paint::solid(ui::Color::Black);
  if (tier >= 1 || books) {
    stamp(target, 44, 217, shelves);
    stamp(target, 54, 172, plant);
    for (unsigned i = 0; i < books && i < 7; ++i) stamp(target, 51 + i * 13, 268, spine);
  }
  if (tier >= 2) {
    stamp(target, 396, 104, lamp);
    target.fill({432, 152, 6, 149}, ink);
    target.fill({421, 300, 28, 3}, ink);
    target.fill({416, 303, 38, 4}, ink);
  }
  if (tier >= 3) {
    target.fill({374, 223, 106, 88}, ui::Paint::solid(ui::Color::White));
    stamp(target, 374, 223, chair);
  }
}

inline constexpr char moonTiles[][18] = {
    "      ######",
    "    ##    #",
    "   #     #",
    "  #     #",
    " #     #",
    " #     #",
    "#      #",
    "#      #",
    "#       #",
    " #       ##",
    " #         #####",
    "  #           #",
    "   ##       ##",
    "     #######",
};
inline constexpr Sprite crescent(moonTiles);

inline constexpr char mugTiles[][25] = {
    "     #   #   #",
    "    #   #   #",
    "    #   #   #",
    "     #   #   #",
    "    #   #   #",
    "",
    " ##################",
    " #                ####",
    " #    ##    ##    #   #",
    " #   ####  ####   ###  #",
    " #   ##########   # #  #",
    " #    ########    # #  #",
    " #     ######     ### #",
    " #      ####      #  #",
    "  #      ##      ####",
    "  #              #",
    "   ##          ##",
    "     ##########",
    "#####################",
    "  #################",
};
inline constexpr Sprite mug(mugTiles);

inline constexpr char trophyTiles[][26] = {
    "    #################",
    "    #               #",
    "#####       #       #####",
    "#   #      ###      #   #",
    "# # #      ###      # # #",
    "# # #   #########   # # #",
    "# # #    #######    # # #",
    " #   #    #####    #   #",
    "  #  #   ### ###   #  #",
    "   #  #  #     #  #  #",
    "    ###           ###",
    "       ##       ##",
    "         #######",
    "           ###",
    "           ###",
    "          #####",
    "        #########",
    "      #############",
    "      #           #",
    "     ###############",
};
inline constexpr Sprite trophy(trophyTiles);

inline constexpr char waveTiles[][13] = {
    " ##",
    "   ##",
    "     #",
    " ##   #",
    "   #   #",
    "    #   #",
    "     #  #",
    "     #   #",
    "         #",
};
inline constexpr Sprite wave(waveTiles);

inline void night(ui::DisplayTarget& target, int x, int y) {
  stamp(target, x + 8, y + 8, crescent, 2);
  stamp(target, x + 46, y + 26, spark, 2);
  stamp(target, x + 5, y + 46, spark, 1);
}

inline void welcome(ui::DisplayTarget& target, int x, int y) {
  const auto paper = ui::Paint::solid(ui::Color::White);
  target.fill({static_cast<int16_t>(x + 140), static_cast<int16_t>(y + 84), 26, 28}, paper);
  stamp(target, x + 140, y + 96, smile, 2);
  stamp(target, x + 39, y + 21, heart, 2);
  stamp(target, x + 222, y + 104, wave, 2);
}

inline void celebrate(ui::DisplayTarget& target, int x, int y) {
  const auto paper = ui::Paint::solid(ui::Color::White);
  target.fill({static_cast<int16_t>(x + 92), static_cast<int16_t>(y + 88), 26, 28}, paper);
  target.fill({static_cast<int16_t>(x + 140), static_cast<int16_t>(y + 84), 26, 28}, paper);
  stamp(target, x + 92, y + 96, smile, 2);
  stamp(target, x + 140, y + 96, smile, 2);
  stamp(target, x + 194, y + 12, heart, 2);
  stamp(target, x + 24, y + 62, spark, 2);
  stamp(target, x + 212, y + 96, spark, 2);
}
}  // namespace readingNook
