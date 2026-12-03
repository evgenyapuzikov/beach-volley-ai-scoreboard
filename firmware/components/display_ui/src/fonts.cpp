// SPDX-License-Identifier: MIT
//
// Font tables. Hand-tunable: edit the ASCII art directly ('#' = lit).
#include "display_ui/fonts.hpp"

#include <algorithm>

namespace beachref::display {
namespace {

// clang-format off
// 12x24 score digits, 3 px strokes, rounded outer corners.
constexpr const char* kScoreDigitRows[10][kScoreDigitHeight] = {
    { // 0
        ".##########.",
        "############",
        "############",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "############",
        "############",
        ".##########.",
    },
    { // 1
        ".....###....",
        "....####....",
        "...#####....",
        "..######....",
        ".....###....",
        ".....###....",
        ".....###....",
        ".....###....",
        ".....###....",
        ".....###....",
        ".....###....",
        ".....###....",
        ".....###....",
        ".....###....",
        ".....###....",
        ".....###....",
        ".....###....",
        ".....###....",
        ".....###....",
        ".....###....",
        ".....###....",
        ".....###....",
        ".....###....",
        ".....###....",
    },
    { // 2
        ".##########.",
        "############",
        "############",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        "############",
        "############",
        "############",
        "###.........",
        "###.........",
        "###.........",
        "###.........",
        "###.........",
        "###.........",
        "###.........",
        "###.........",
        "############",
        "############",
        ".##########.",
    },
    { // 3
        ".##########.",
        "############",
        "############",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        "############",
        "############",
        "############",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        "############",
        "############",
        ".##########.",
    },
    { // 4
        ".##......##.",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "############",
        "############",
        "############",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........##.",
    },
    { // 5
        ".##########.",
        "############",
        "############",
        "###.........",
        "###.........",
        "###.........",
        "###.........",
        "###.........",
        "###.........",
        "###.........",
        "############",
        "############",
        "############",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        "############",
        "############",
        ".##########.",
    },
    { // 6
        ".##########.",
        "############",
        "############",
        "###.........",
        "###.........",
        "###.........",
        "###.........",
        "###.........",
        "###.........",
        "###.........",
        "############",
        "############",
        "############",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "############",
        "############",
        ".##########.",
    },
    { // 7
        ".##########.",
        "############",
        "############",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........##.",
    },
    { // 8
        ".##########.",
        "############",
        "############",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "############",
        "############",
        "############",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "############",
        "############",
        ".##########.",
    },
    { // 9
        ".##########.",
        "############",
        "############",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "###......###",
        "############",
        "############",
        "############",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        ".........###",
        "############",
        "############",
        ".##########.",
    },
};

// 5x7 text font.
constexpr const char* kText_A[7] = {".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"};
constexpr const char* kText_B[7] = {"####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."};
constexpr const char* kText_C[7] = {".###.", "#...#", "#....", "#....", "#....", "#...#", ".###."};
constexpr const char* kText_D[7] = {"####.", "#...#", "#...#", "#...#", "#...#", "#...#", "####."};
constexpr const char* kText_E[7] = {"#####", "#....", "#....", "####.", "#....", "#....", "#####"};
constexpr const char* kText_F[7] = {"#####", "#....", "#....", "####.", "#....", "#....", "#...."};
constexpr const char* kText_G[7] = {".###.", "#...#", "#....", "#.###", "#...#", "#...#", ".###."};
constexpr const char* kText_H[7] = {"#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"};
constexpr const char* kText_I[7] = {".###.", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."};
constexpr const char* kText_J[7] = {"..###", "...#.", "...#.", "...#.", "...#.", "#..#.", ".##.."};
constexpr const char* kText_K[7] = {"#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"};
constexpr const char* kText_L[7] = {"#....", "#....", "#....", "#....", "#....", "#....", "#####"};
constexpr const char* kText_M[7] = {"#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#"};
constexpr const char* kText_N[7] = {"#...#", "#...#", "##..#", "#.#.#", "#..##", "#...#", "#...#"};
constexpr const char* kText_O[7] = {".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."};
constexpr const char* kText_P[7] = {"####.", "#...#", "#...#", "####.", "#....", "#....", "#...."};
constexpr const char* kText_Q[7] = {".###.", "#...#", "#...#", "#...#", "#.#.#", "#..#.", ".##.#"};
constexpr const char* kText_R[7] = {"####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"};
constexpr const char* kText_S[7] = {".####", "#....", "#....", ".###.", "....#", "....#", "####."};
constexpr const char* kText_T[7] = {"#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."};
constexpr const char* kText_U[7] = {"#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."};
constexpr const char* kText_V[7] = {"#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.."};
constexpr const char* kText_W[7] = {"#...#", "#...#", "#...#", "#.#.#", "#.#.#", "#.#.#", ".#.#."};
constexpr const char* kText_X[7] = {"#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#"};
constexpr const char* kText_Y[7] = {"#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."};
constexpr const char* kText_Z[7] = {"#####", "....#", "...#.", "..#..", ".#...", "#....", "#####"};
constexpr const char* kText_0[7] = {".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###."};
constexpr const char* kText_1[7] = {"..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."};
constexpr const char* kText_2[7] = {".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"};
constexpr const char* kText_3[7] = {"#####", "...#.", "..#..", "...#.", "....#", "#...#", ".###."};
constexpr const char* kText_4[7] = {"...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."};
constexpr const char* kText_5[7] = {"#####", "#....", "####.", "....#", "....#", "#...#", ".###."};
constexpr const char* kText_6[7] = {"..##.", ".#...", "#....", "####.", "#...#", "#...#", ".###."};
constexpr const char* kText_7[7] = {"#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..."};
constexpr const char* kText_8[7] = {".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."};
constexpr const char* kText_9[7] = {".###.", "#...#", "#...#", ".####", "....#", "...#.", ".##.."};
constexpr const char* kText_space[7] = {".....", ".....", ".....", ".....", ".....", ".....", "....."};
constexpr const char* kText_dot[7] = {".....", ".....", ".....", ".....", ".....", ".##..", ".##.."};
constexpr const char* kText_dash[7] = {".....", ".....", ".....", ".###.", ".....", ".....", "....."};
constexpr const char* kText_bang[7] = {"..#..", "..#..", "..#..", "..#..", "..#..", ".....", "..#.."};
constexpr const char* kText_colon[7] = {".....", ".##..", ".##..", ".....", ".##..", ".##..", "....."};
constexpr const char* kText_question[7] = {".###.", "#...#", "....#", "...#.", "..#..", ".....", "..#.."};
constexpr const char* kText_slash[7] = {"....#", "....#", "...#.", "..#..", ".#...", "#....", "#...."};
constexpr const char* kText_comma[7] = {".....", ".....", ".....", ".....", ".##..", "..#..", ".#..."};
constexpr const char* kText_apostrophe[7] = {"..#..", "..#..", ".#...", ".....", ".....", ".....", "....."};
constexpr const char* kText_quote[7] = {".#.#.", ".#.#.", ".....", ".....", ".....", ".....", "....."};
constexpr const char* kText_amp[7] = {".##..", "#..#.", "#.#..", ".#...", "#.#.#", "#..#.", ".##.#"};
constexpr const char* kText_plus[7] = {".....", "..#..", "..#..", "#####", "..#..", "..#..", "....."};
constexpr const char* kText_lparen[7] = {"...#.", "..#..", ".#...", ".#...", ".#...", "..#..", "...#."};
constexpr const char* kText_rparen[7] = {".#...", "..#..", "...#.", "...#.", "...#.", "..#..", ".#..."};
constexpr const char* kText_hash[7] = {".#.#.", ".#.#.", "#####", ".#.#.", "#####", ".#.#.", ".#.#."};
constexpr const char* kText_at[7] = {".###.", "#...#", "#.###", "#.#.#", "#.###", "#....", ".###."};
constexpr const char* kText_percent[7] = {"##..#", "##..#", "...#.", "..#..", ".#...", "#..##", "#..##"};
constexpr const char* kText_star[7] = {".....", "..#..", "#.#.#", ".###.", "#.#.#", "..#..", "....."};
constexpr const char* kText_equals[7] = {".....", ".....", "#####", ".....", "#####", ".....", "....."};
constexpr const char* kText_semicolon[7] = {".....", ".##..", ".##..", ".....", ".##..", "..#..", ".#..."};
constexpr const char* kText_underscore[7] = {".....", ".....", ".....", ".....", ".....", ".....", "#####"};
constexpr const char* kText_lt[7] = {"...#.", "..#..", ".#...", "#....", ".#...", "..#..", "...#."};
constexpr const char* kText_gt[7] = {".#...", "..#..", "...#.", "....#", "...#.", "..#..", ".#..."};
constexpr const char* kText_lbracket[7] = {".###.", ".#...", ".#...", ".#...", ".#...", ".#...", ".###."};
constexpr const char* kText_rbracket[7] = {".###.", "...#.", "...#.", "...#.", "...#.", "...#.", ".###."};
constexpr const char* kText_dollar[7] = {"..#..", ".####", "#.#..", ".###.", "..#.#", "####.", "..#.."};
constexpr const char* kText_caret[7] = {"..#..", ".#.#.", "#...#", ".....", ".....", ".....", "....."};
constexpr const char* kText_backtick[7] = {".#...", "..#..", "...#.", ".....", ".....", ".....", "....."};
constexpr const char* kText_tilde[7] = {".....", ".....", ".#...", "#.#.#", "...#.", ".....", "....."};
constexpr const char* kText_lbrace[7] = {"...#.", "..#..", "..#..", ".#...", "..#..", "..#..", "...#."};
constexpr const char* kText_rbrace[7] = {".#...", "..#..", "..#..", "...#.", "..#..", "..#..", ".#..."};
constexpr const char* kText_pipe[7] = {"..#..", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."};
constexpr const char* kText_backslash[7] = {"#....", "#....", ".#...", "..#..", "...#.", "....#", "....#"};

// 3x5 tiny digits.
constexpr const char* kTiny_0[5] = {"###", "#.#", "#.#", "#.#", "###"};
constexpr const char* kTiny_1[5] = {".#.", "##.", ".#.", ".#.", "###"};
constexpr const char* kTiny_2[5] = {"###", "..#", "###", "#..", "###"};
constexpr const char* kTiny_3[5] = {"###", "..#", "###", "..#", "###"};
constexpr const char* kTiny_4[5] = {"#.#", "#.#", "###", "..#", "..#"};
constexpr const char* kTiny_5[5] = {"###", "#..", "###", "..#", "###"};
constexpr const char* kTiny_6[5] = {"###", "#..", "###", "#.#", "###"};
constexpr const char* kTiny_7[5] = {"###", "..#", "..#", "..#", "..#"};
constexpr const char* kTiny_8[5] = {"###", "#.#", "###", "#.#", "###"};
constexpr const char* kTiny_9[5] = {"###", "#.#", "###", "..#", "###"};
constexpr const char* kTiny_dash[5] = {"...", "...", "###", "...", "..."};
constexpr const char* kTiny_colon[5] = {".", "#", ".", "#", "."};
constexpr const char* kTiny_slash[5] = {"..#", "..#", ".#.", "#..", "#.."};

// 12x24 "varsity" digits (athletic block): octagon outline, rectangular holes,
// 4 px stems, ears on 2 3 5 6 7 9, a V waist on 8. The face is 11x23; the
// last column and row stay dark for the 1 px 3D shadow (DigitStyle).
constexpr const char* kVarsityDigitRows[10][kScoreDigitHeight] = {
    { // 0
        "...#####....",
        "..#######...",
        ".#########..",
        "###########.",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "###########.",
        ".#########..",
        "..#######...",
        "...#####....",
        "............",
    },
    { // 1
        "...#####....",
        "...#####....",
        "..######....",
        ".#######....",
        ".#######....",
        ".#######....",
        "....####....",
        "....####....",
        "....####....",
        "....####....",
        "....####....",
        "....####....",
        "....####....",
        "....####....",
        "....####....",
        "....####....",
        "....####....",
        "....####....",
        "....####....",
        ".##########.",
        ".##########.",
        ".##########.",
        ".##########.",
        "............",
    },
    { // 2
        "...#####....",
        "..#######...",
        ".#########..",
        "###########.",
        "####...####.",
        "####...####.",
        "####...####.",
        ".......####.",
        ".......####.",
        "...########.",
        "..########..",
        ".########...",
        "########....",
        "####........",
        "####........",
        "####........",
        "####........",
        "####........",
        "####........",
        "###########.",
        "###########.",
        ".#########..",
        "..#######...",
        "............",
    },
    { // 3
        "...#####....",
        "..#######...",
        ".#########..",
        "###########.",
        "####...####.",
        "####...####.",
        ".......####.",
        ".......####.",
        ".......####.",
        ".......####.",
        ".....######.",
        "....######..",
        ".....######.",
        ".......####.",
        ".......####.",
        ".......####.",
        ".......####.",
        "####...####.",
        "####...####.",
        "###########.",
        ".#########..",
        "..#######...",
        "...#####....",
        "............",
    },
    { // 4
        "......####..",
        "......####..",
        ".....#####..",
        ".....#####..",
        "....######..",
        "....######..",
        "...#######..",
        "...#######..",
        "..########..",
        "..########..",
        ".####.####..",
        ".####.####..",
        "####..####..",
        "####..####..",
        "###########.",
        "###########.",
        ".#########..",
        "..########..",
        "......####..",
        "......####..",
        "......####..",
        "......####..",
        "......####..",
        "............",
    },
    { // 5
        "..#######...",
        ".#########..",
        "###########.",
        "###########.",
        "####........",
        "####........",
        "####........",
        "####........",
        "####........",
        "########....",
        "#########...",
        "##########..",
        "###########.",
        ".......####.",
        ".......####.",
        ".......####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "###########.",
        ".#########..",
        "..#######...",
        "...#####....",
        "............",
    },
    { // 6
        "...#####....",
        "..#######...",
        ".#########..",
        "###########.",
        "####...####.",
        "####...####.",
        "####........",
        "####........",
        "####........",
        "########....",
        "#########...",
        "##########..",
        "###########.",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "###########.",
        ".#########..",
        "..#######...",
        "...#####....",
        "............",
    },
    { // 7
        "...######...",
        "..########..",
        ".##########.",
        "###########.",
        "####...####.",
        "####...####.",
        ".......####.",
        "......####..",
        "......####..",
        "......####..",
        "......####..",
        ".....####...",
        ".....####...",
        ".....####...",
        ".....####...",
        ".....####...",
        "....####....",
        "....####....",
        "....####....",
        "....####....",
        "...####.....",
        "...####.....",
        "...####.....",
        "............",
    },
    { // 8
        "...#####....",
        "..#######...",
        ".#########..",
        "###########.",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        ".#########..",
        "..#######...",
        "..#######...",
        ".#########..",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "###########.",
        ".#########..",
        "..#######...",
        "...#####....",
        "............",
    },
    { // 9
        "...#####....",
        "..#######...",
        ".#########..",
        "###########.",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "###########.",
        ".##########.",
        "..#########.",
        "...########.",
        ".......####.",
        ".......####.",
        ".......####.",
        "####...####.",
        "####...####.",
        "####...####.",
        "###########.",
        ".#########..",
        "..#######...",
        "...#####....",
        "............",
    },
};
// clang-format on

const Glyph kScoreDigits[10] = {
    {kScoreDigitRows[0], kScoreDigitWidth, kScoreDigitHeight},
    {kScoreDigitRows[1], kScoreDigitWidth, kScoreDigitHeight},
    {kScoreDigitRows[2], kScoreDigitWidth, kScoreDigitHeight},
    {kScoreDigitRows[3], kScoreDigitWidth, kScoreDigitHeight},
    {kScoreDigitRows[4], kScoreDigitWidth, kScoreDigitHeight},
    {kScoreDigitRows[5], kScoreDigitWidth, kScoreDigitHeight},
    {kScoreDigitRows[6], kScoreDigitWidth, kScoreDigitHeight},
    {kScoreDigitRows[7], kScoreDigitWidth, kScoreDigitHeight},
    {kScoreDigitRows[8], kScoreDigitWidth, kScoreDigitHeight},
    {kScoreDigitRows[9], kScoreDigitWidth, kScoreDigitHeight},
};

const Glyph kVarsityDigits[10] = {
    {kVarsityDigitRows[0], kScoreDigitWidth, kScoreDigitHeight},
    {kVarsityDigitRows[1], kScoreDigitWidth, kScoreDigitHeight},
    {kVarsityDigitRows[2], kScoreDigitWidth, kScoreDigitHeight},
    {kVarsityDigitRows[3], kScoreDigitWidth, kScoreDigitHeight},
    {kVarsityDigitRows[4], kScoreDigitWidth, kScoreDigitHeight},
    {kVarsityDigitRows[5], kScoreDigitWidth, kScoreDigitHeight},
    {kVarsityDigitRows[6], kScoreDigitWidth, kScoreDigitHeight},
    {kVarsityDigitRows[7], kScoreDigitWidth, kScoreDigitHeight},
    {kVarsityDigitRows[8], kScoreDigitWidth, kScoreDigitHeight},
    {kVarsityDigitRows[9], kScoreDigitWidth, kScoreDigitHeight},
};

struct TextEntry {
  char ch;
  Glyph glyph;
};

const TextEntry kTextGlyphs[] = {
    {'A', {kText_A, 5, 7}},
    {'B', {kText_B, 5, 7}},
    {'C', {kText_C, 5, 7}},
    {'D', {kText_D, 5, 7}},
    {'E', {kText_E, 5, 7}},
    {'F', {kText_F, 5, 7}},
    {'G', {kText_G, 5, 7}},
    {'H', {kText_H, 5, 7}},
    {'I', {kText_I, 5, 7}},
    {'J', {kText_J, 5, 7}},
    {'K', {kText_K, 5, 7}},
    {'L', {kText_L, 5, 7}},
    {'M', {kText_M, 5, 7}},
    {'N', {kText_N, 5, 7}},
    {'O', {kText_O, 5, 7}},
    {'P', {kText_P, 5, 7}},
    {'Q', {kText_Q, 5, 7}},
    {'R', {kText_R, 5, 7}},
    {'S', {kText_S, 5, 7}},
    {'T', {kText_T, 5, 7}},
    {'U', {kText_U, 5, 7}},
    {'V', {kText_V, 5, 7}},
    {'W', {kText_W, 5, 7}},
    {'X', {kText_X, 5, 7}},
    {'Y', {kText_Y, 5, 7}},
    {'Z', {kText_Z, 5, 7}},
    {'0', {kText_0, 5, 7}},
    {'1', {kText_1, 5, 7}},
    {'2', {kText_2, 5, 7}},
    {'3', {kText_3, 5, 7}},
    {'4', {kText_4, 5, 7}},
    {'5', {kText_5, 5, 7}},
    {'6', {kText_6, 5, 7}},
    {'7', {kText_7, 5, 7}},
    {'8', {kText_8, 5, 7}},
    {'9', {kText_9, 5, 7}},
    {' ', {kText_space, 5, 7}},
    {'.', {kText_dot, 5, 7}},
    {'-', {kText_dash, 5, 7}},
    {'!', {kText_bang, 5, 7}},
    {':', {kText_colon, 5, 7}},
    {'?', {kText_question, 5, 7}},
    {'/', {kText_slash, 5, 7}},
    {',', {kText_comma, 5, 7}},
    {'\'', {kText_apostrophe, 5, 7}},
    {'"', {kText_quote, 5, 7}},
    {'&', {kText_amp, 5, 7}},
    {'+', {kText_plus, 5, 7}},
    {'(', {kText_lparen, 5, 7}},
    {')', {kText_rparen, 5, 7}},
    {'#', {kText_hash, 5, 7}},
    {'@', {kText_at, 5, 7}},
    {'%', {kText_percent, 5, 7}},
    {'*', {kText_star, 5, 7}},
    {'=', {kText_equals, 5, 7}},
    {';', {kText_semicolon, 5, 7}},
    {'_', {kText_underscore, 5, 7}},
    {'<', {kText_lt, 5, 7}},
    {'>', {kText_gt, 5, 7}},
    {'[', {kText_lbracket, 5, 7}},
    {']', {kText_rbracket, 5, 7}},
    {'$', {kText_dollar, 5, 7}},
    {'^', {kText_caret, 5, 7}},
    {'`', {kText_backtick, 5, 7}},
    {'~', {kText_tilde, 5, 7}},
    {'{', {kText_lbrace, 5, 7}},
    {'}', {kText_rbrace, 5, 7}},
    {'|', {kText_pipe, 5, 7}},
    {'\\', {kText_backslash, 5, 7}},
};

const TextEntry kTinyGlyphs[] = {
    {'0', {kTiny_0, 3, 5}},
    {'1', {kTiny_1, 3, 5}},
    {'2', {kTiny_2, 3, 5}},
    {'3', {kTiny_3, 3, 5}},
    {'4', {kTiny_4, 3, 5}},
    {'5', {kTiny_5, 3, 5}},
    {'6', {kTiny_6, 3, 5}},
    {'7', {kTiny_7, 3, 5}},
    {'8', {kTiny_8, 3, 5}},
    {'9', {kTiny_9, 3, 5}},
    {'-', {kTiny_dash, 3, 5}},
    {':', {kTiny_colon, 1, 5}},
    {'/', {kTiny_slash, 3, 5}},
};

}  // namespace

const Glyph* score_digit_glyph(int d, DigitFont font) {
  if (d < 0 || d > 9) return nullptr;
  return font == DigitFont::Varsity ? &kVarsityDigits[d] : &kScoreDigits[d];
}

namespace {

constexpr struct {
  DigitFont font;
  const char* name;
} kFontNames[] = {{DigitFont::Classic, "classic"}, {DigitFont::Varsity, "varsity"}};
constexpr struct {
  DigitStyle style;
  const char* name;
} kStyleNames[] = {{DigitStyle::Flat, "flat"},     {DigitStyle::Gradient, "gradient"},
                   {DigitStyle::Bevel, "bevel"},   {DigitStyle::Shadow, "shadow"},
                   {DigitStyle::Bevel3d, "bevel_3d"}};

// Shades in 1/256 steps: fixed-point, same result on every platform.
Rgb scaled(Rgb c, int num) {
  auto f = [num](uint8_t v) { return static_cast<uint8_t>(std::min(255, (v * num + 128) / 256)); };
  return Rgb{f(c.r), f(c.g), f(c.b)};
}
Rgb toward_white(Rgb c, int num) {  // num/256 of the way to white
  auto f = [num](uint8_t v) { return static_cast<uint8_t>(v + ((255 - v) * num + 128) / 256); };
  return Rgb{f(c.r), f(c.g), f(c.b)};
}
constexpr int kHighlight = 128;  // bevel: light edge, half way to white
constexpr int kBody = 230;       // bevel: face, 90 %
constexpr int kDark = 141;       // bevel: dark edge, 55 %
constexpr int kShadow = 56;      // shadow / 3D extrusion, 22 %

}  // namespace

const char* digit_font_name(DigitFont f) {
  for (const auto& e : kFontNames)
    if (e.font == f) return e.name;
  return "classic";
}
const char* digit_style_name(DigitStyle s) {
  for (const auto& e : kStyleNames)
    if (e.style == s) return e.name;
  return "flat";
}
bool parse_digit_font(const std::string& name, DigitFont* out) {
  for (const auto& e : kFontNames)
    if (name == e.name) {
      *out = e.font;
      return true;
    }
  return false;
}
bool parse_digit_style(const std::string& name, DigitStyle* out) {
  for (const auto& e : kStyleNames)
    if (name == e.name) {
      *out = e.style;
      return true;
    }
  return false;
}

void draw_score_digit(ICanvas& canvas, int d, int x, int y, Rgb color, DigitLook look) {
  const Glyph* g = score_digit_glyph(d, look.font);
  if (g == nullptr) return;
  const auto lit = [g](int col, int row) {
    return col >= 0 && row >= 0 && col < g->width && row < g->height && g->rows[row][col] == '#';
  };
  // Shadow first, so the face is never covered by it.
  if (look.style == DigitStyle::Shadow || look.style == DigitStyle::Bevel3d) {
    const Rgb shade = scaled(color, kShadow);
    for (int row = 0; row < g->height; ++row)
      for (int col = 0; col < g->width; ++col) {
        if (!lit(col, row)) continue;
        if (!lit(col + 1, row + 1)) canvas.set_pixel(x + col + 1, y + row + 1, shade);
        if (look.style == DigitStyle::Bevel3d) {  // solid extrusion: also right and below
          if (!lit(col + 1, row)) canvas.set_pixel(x + col + 1, y + row, shade);
          if (!lit(col, row + 1)) canvas.set_pixel(x + col, y + row + 1, shade);
        }
      }
  }
  for (int row = 0; row < g->height; ++row)
    for (int col = 0; col < g->width; ++col) {
      if (!lit(col, row)) continue;
      Rgb c = color;
      switch (look.style) {
        case DigitStyle::Flat:
        case DigitStyle::Shadow: break;
        case DigitStyle::Gradient: c = scaled(color, 256 - 128 * row / (g->height - 1)); break;
        case DigitStyle::Bevel:
        case DigitStyle::Bevel3d: {
          const bool hi = !lit(col - 1, row) || !lit(col, row - 1);
          const bool lo = !lit(col + 1, row) || !lit(col, row + 1);
          c = hi && !lo ? toward_white(color, kHighlight) : lo && !hi ? scaled(color, kDark) : scaled(color, kBody);
          break;
        }
      }
      canvas.set_pixel(x + col, y + row, c);
    }
}

const Glyph& text_glyph(char c) {
  if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
  for (const TextEntry& e : kTextGlyphs)
    if (e.ch == c) return e.glyph;
  return text_glyph('?');
}

const Glyph* tiny_glyph(char c) {
  for (const TextEntry& e : kTinyGlyphs)
    if (e.ch == c) return &e.glyph;
  return nullptr;
}

void draw_glyph(ICanvas& canvas, const Glyph& g, int x, int y, Rgb color, int scale_x,
                int scale_y) {
  for (int row = 0; row < g.height; ++row) {
    const char* line = g.rows[row];
    for (int col = 0; col < g.width; ++col) {
      if (line[col] != '#') continue;
      canvas.fill_rect(x + col * scale_x, y + row * scale_y, scale_x, scale_y, color);
    }
  }
}

namespace {

struct StyleMetrics {
  int scale_y;
  int spacing;
};

StyleMetrics metrics(TextStyle style) {
  switch (style) {
    case TextStyle::Banner: return {2, 2};
    case TextStyle::Tiny: return {1, 1};
    case TextStyle::Small: break;
  }
  return {1, 1};
}

const Glyph& glyph_for(char c, TextStyle style) {
  if (style == TextStyle::Tiny) {
    const Glyph* g = tiny_glyph(c);
    return g ? *g : *tiny_glyph('-');
  }
  return text_glyph(c);
}

}  // namespace

int text_height(TextStyle style) {
  if (style == TextStyle::Tiny) return 5;
  return 7 * metrics(style).scale_y;
}

int text_width(const std::string& text, TextStyle style) {
  if (text.empty()) return 0;
  const StyleMetrics m = metrics(style);
  int w = 0;
  for (char c : text) w += glyph_for(c, style).width + m.spacing;
  return w - m.spacing;
}

int draw_text(ICanvas& canvas, const std::string& text, int x, int y, Rgb color, TextStyle style) {
  const StyleMetrics m = metrics(style);
  int cx = x;
  for (char c : text) {
    const Glyph& g = glyph_for(c, style);
    draw_glyph(canvas, g, cx, y, color, 1, m.scale_y);
    cx += g.width + m.spacing;
  }
  return text_width(text, style);
}

}  // namespace beachref::display
