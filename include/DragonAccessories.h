#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace dragon_art {

// Each character is a 2 × 2 tile: '#' is ink, '+' is a half-tone,
// 'o' is a single fleck, '.' is paper, and space leaves the dragon visible.
template <std::size_t Width, std::size_t Height>
struct AccessorySprite {
  static constexpr int16_t width = Width * 2;
  static constexpr int16_t height = Height * 2;
  static constexpr std::size_t stride = (width + 7) / 8;

  int16_t x;
  int16_t y;
  std::array<uint8_t, stride * height> ink{};
  std::array<uint8_t, stride * height> paper{};

  constexpr AccessorySprite(int16_t x, int16_t y, const char (&tiles)[Height][Width + 1]) : x(x), y(y) {
    for (int16_t py = 0; py < height; ++py) {
      for (int16_t px = 0; px < width; ++px) {
        const char tile = tiles[py / 2][px / 2];
        if (tile == ' ' || tile == '\0') continue;
        const bool black = tile == '#' || (tile == '+' && (px + py) % 2 == 0) ||
                           (tile == 'o' && py % 2 == 1 && px % 2 == 0);
        auto& mask = black ? ink : paper;
        mask[py * stride + px / 8] |= static_cast<uint8_t>(0x80 >> (px % 8));
      }
    }
  }
};

template <std::size_t Height, std::size_t RowBytes>
constexpr auto accessorySprite(int16_t x, int16_t y, const char (&tiles)[Height][RowBytes]) {
  return AccessorySprite<RowBytes - 1, Height>(x, y, tiles);
}

inline constexpr char readingCapTiles[][36] = {
    "                ####",
    "              ##..o##",
    "         #####..oo++#####",
    "      ###o..o.o+.o..o...o###",
    "    ##++o..o..+..o.o..+o+o++##",
    "   #++o+...o.+..o..+oo+o+o++++#",
    "  #+o+o++oo.+..o.o+.o+o+++++++#",
    " #+oo++oo+++oo+oo+o++++++o++o+#",
    " #++++++o+++++++++++++oo++o++#",
    " #o+++++++oo++++++++oo+oo+####",
    "  #+o++++++o+++oo++o+######..###",
    "   ##+++o+++++########o..oo..+o+##",
    "    .#######+###++o....o......oo+##",
    "       ..###o++o....o++o++++++++##",
    "          ..###################.",
};
inline constexpr auto readingCap = accessorySprite(95, 32, readingCapTiles);

inline constexpr char topHatTiles[][35] = {
    "                    ######",
    "              ######o..o+###",
    "          ####o....o..o.o+o##",
    "       ###o...o..o..+o++++++#",
    "      #o...o.o+o+oooo+++####",
    "      #o+oo+o++++++#####+++#",
    "       #######+++###++#++++#",
    "       #+o++++####++++#++++#",
    "       #+.o+++#o+++++o++o+#",
    "        #+.o++#o++++++++++#",
    "        #+.o++#+++++++++++#",
    "         #+.o++#++++++#####",
    "         #+o..+########o.+#.",
    "          #o+##..o....o..+#..##",
    "          ##..+o.o...oo+###.o+o##",
    "        ###o#++ooo+#####.o..o.+++#",
    "     ###....#++####++o......o+++#",
    "    #o..o..o.##++o.......oo+++##",
    "   #+o...oo+o.o.......o+o+++###",
    "    ###++++o+oo+o+++++++####",
    "       .###############.",
};
inline constexpr auto topHat = accessorySprite(93, 22, topHatTiles);

inline constexpr char roundGlassesTiles[][45] = {
    "       #######                #######",
    "     ###########            ###########",
    "    #o         o#          #o         o#",
    "   #o           o#        #o           o#",
    "  #o             o#      #o             o#",
    "  #o             o#      #o             o#",
    " #o               o#    #o               o#",
    " #o               o#    #o               o#",
    " #o               o# ## #o               o#",
    "##o               o##  ##o               o##",
    "##o               o#    #o               o##",
    " #o               o#    #o               o#",
    " #o               o#    #o               o#",
    " #o               o#    #o               o#",
    "  #o             o#      #o             o#",
    "  #o             o#      #o             o#",
    "   #o           o#        #o           o#",
    "    #o         o#          #o         o#",
    "     ###########            ###########",
    "       #######                #######",
};
inline constexpr auto roundGlasses = accessorySprite(84, 80, roundGlassesTiles);

inline constexpr char squareGlassesTiles[][45] = {
    "     ###########            ###########",
    "   ###############        ###############",
    "  #o             o#      #o             o#",
    " #o               o#    #o               o#",
    " #o               o#    #o               o#",
    " #o               o#    #o               o#",
    " #o               o#    #o               o#",
    " #o               o#    #o               o#",
    " #o               o# ## #o               o#",
    "##o               o##  ##o               o##",
    "##o               o#    #o               o##",
    " #o               o#    #o               o#",
    " #o               o#    #o               o#",
    " #o               o#    #o               o#",
    " #o               o#    #o               o#",
    " #o               o#    #o               o#",
    " #o               o#    #o               o#",
    "  #o             o#      #o             o#",
    "   ###############        ###############",
    "     ###########            ###########",
};
inline constexpr auto squareGlasses = accessorySprite(84, 80, squareGlassesTiles);

inline constexpr char starMedalTiles[][18] = {
    "    o        o",
    "    #o      o#",
    "     #o    o#",
    "      #o  o#",
    "       ####",
    "        ##",
    "        ##",
    "       #oo#",
    "   ####o..o####",
    "    #o+o..o+o#",
    "     #o.+o.o#",
    "      #o.o+#",
    "     #o.##o+#",
    "     #o#  #+#",
    "      #    #",
};
inline constexpr auto starMedal = accessorySprite(111, 137, starMedalTiles);

inline constexpr char ribbonMedalTiles[][18] = {
    "    o+      +o",
    "    #o#    #o#",
    "     #o#  #o#",
    "      #o##o#",
    "       #oo#",
    "       ####",
    "     ##o..o##",
    "    #o......o#",
    "    #..#..#.+#",
    "    #..####.+#",
    "    #..####.+#",
    "     #o....+#",
    "      ######",
    "      #o##o#",
    "     #o#  #o#",
    "     ##    ##",
};
inline constexpr auto ribbonMedal = accessorySprite(111, 138, ribbonMedalTiles);

inline constexpr char lanternTiles[][14] = {
    "  ##",
    " #  #",
    " #  o#",
    "  #  o#",
    "   # o#",
    "    #o.#",
    "     ###",
    "    #ooo#",
    "   #o..o+#",
    "  #+o.oo++#",
    "  #########",
    "   ###o###",
    "   #+o...o#",
    "   #++...+#",
    "  #+o...o++#",
    "  #+.o#..o+#",
    " #+o.#o+.o++#",
    " #+..##.o+++#",
    " #+.o.oo.o++#",
    "  #+o...o++#",
    "  #++o..+++#",
    "   ########",
    "   #o.o.oo#",
    "  #+o++o+++#",
    "   ########",
};
inline constexpr auto lantern = accessorySprite(190, 126, lanternTiles);

inline constexpr char pocketBookTiles[][27] = {
    "                      ##",
    "           #        ##o#",
    "     ##  ##o##    ##..o##",
    "    #o###....o# ##o.o..+#",
    "   #.o.....o..##....##o+#",
    "  ##..###....o#o.###..o++#",
    "  #+.o...##..o##o...o.+++#",
    "  #+..###....o##.###.o+++#",
    " #+......##..o##o....o+++#",
    " #+.###......o##..###o+++#",
    " #+.....###..o##o...o+++#",
    " #+.......oo###o.o+++++#",
    " #++o..oo##o..o###++o+#",
    "  #+o#####+o....o####+#",
    "   ####    ##o..o++###",
    "             ###o++#",
    "                ####",
};
inline constexpr auto pocketBook = accessorySprite(165, 115, pocketBookTiles);

}  // namespace dragon_art
