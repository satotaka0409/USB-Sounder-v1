#pragma once

#include <array>
#include <cstdint>

// 周期波形の 1 サンプルを、位相から整数演算だけで求める (FPU 不要)。
// 位相は 32bit (2^32 = 1 周期)、出力は 24bit 符号付き (Q23、±kFullScale)。
// 測定器の信号発生器 (labo) とゲームのシンセ (sound) が共用する。
namespace util::waveform {

constexpr std::int32_t kFullScale = (1 << 23) - 1;  // 24bit の最大値 (Q23 の +1.0 に近い値)

namespace detail {

constexpr unsigned kQuarterSteps = 256;  // 1/4 周期の分割数
constexpr double kHalfPi = 1.57079632679489661923;  // π/2

// テイラー展開による sin (0〜π/2 で使う)。テーブル生成専用でコンパイル時に評価するため、
// 実行時の double 演算は発生しない (Q23 の精度確保のため float にしない)
// 引数: x = 角度 (ラジアン、0〜π/2)
// 戻り値: sin(x) (double)
constexpr double taylor_sin(double x) {
    double term = x, sum = x;
    for (int n = 1; n <= 8; ++n) {
        term *= -x * x / ((2 * n) * (2 * n + 1));
        sum += term;
    }
    return sum;
}

// sin の 1/4 周期テーブル (Q23)。補間用に 257 点 (0〜π/2 を両端含む)
// 引数: なし
// 戻り値: テーブル (添字 i が角度 π/2 × i / 256 の sin × kFullScale)
constexpr std::array<std::int32_t, kQuarterSteps + 1> make_sine_table() {
    std::array<std::int32_t, kQuarterSteps + 1> t{};
    for (unsigned i = 0; i <= kQuarterSteps; ++i) {
        const double v = taylor_sin(kHalfPi * i / kQuarterSteps) * kFullScale;
        t[i] = static_cast<std::int32_t>(v + 0.5);
    }
    return t;
}

inline constexpr auto kSineTable = make_sine_table();  // sine() が引く 1/4 周期テーブル

}  // namespace detail

// 正弦波。1/4 周期テーブル + 線形補間
// 引数: phase = 位相 (32bit、2^32 = 1 周期、0 が 0 度)
// 戻り値: 振幅 (Q23、-kFullScale〜kFullScale)
constexpr std::int32_t sine(std::uint32_t phase) {
    const unsigned quadrant = phase >> 30;
    std::uint32_t x = phase & 0x3FFFFFFFu;
    if (quadrant & 1) x = 0x3FFFFFFFu - x;  // 第 2/4 象限は折り返す
    const unsigned i = x >> 22;
    const std::int64_t frac = (x >> 6) & 0xFFFF;
    const std::int32_t a = detail::kSineTable[i];
    const std::int32_t b = detail::kSineTable[i + 1];
    const std::int32_t v = a + static_cast<std::int32_t>(((static_cast<std::int64_t>(b) - a) * frac) >> 16);
    return quadrant & 2 ? -v : v;  // 後半周期は符号反転
}

// 矩形波。位相が threshold 未満の間が +、それ以外が − (threshold = 0x80000000 でデューティー 50%)
// 引数: phase = 位相 (32bit、2^32 = 1 周期)、
//       threshold = + の期間の終わりの位相 (既定は 0x80000000。duty_threshold() で求める)
// 戻り値: +kFullScale または -kFullScale
constexpr std::int32_t square(std::uint32_t phase, std::uint32_t threshold = 0x80000000u) {
    return phase < threshold ? kFullScale : -kFullScale;
}

// 立ち上がりのこぎり波 (位相 0 で −フルスケール、周期の終わりで +フルスケール手前まで直線で上がり、折り返す)
// 引数: phase = 位相 (32bit、2^32 = 1 周期)
// 戻り値: 振幅 (Q23、-(1 << 23)〜kFullScale)
constexpr std::int32_t sawtooth(std::uint32_t phase) {
    return static_cast<std::int32_t>(phase >> 8) - (1 << 23);
}

// 三角波。位相を 1/4 周期ずらして 0 から立ち上がるようにし、前半は上昇・後半は下降させる
// 引数: phase = 位相 (32bit、2^32 = 1 周期)
// 戻り値: 振幅 (Q23、-(1 << 23)〜kFullScale)
constexpr std::int32_t triangle(std::uint32_t phase) {
    const std::uint32_t q = phase + 0x40000000u;
    const std::uint32_t folded = q < 0x80000000u ? q : ~q;
    return static_cast<std::int32_t>(folded >> 7) - (1 << 23);
}

// デューティー比 (0〜1000 = 0〜100%) を、square() のしきい値 (32bit 位相) に変換する
// 引数: permille = デューティー比 (千分率、1000 以上は 1000 として扱う)
// 戻り値: square() の threshold (1000 以上のときは 0xFFFFFFFF)
constexpr std::uint32_t duty_threshold(std::uint32_t permille) {
    if (permille >= 1000) return 0xFFFFFFFFu;
    return static_cast<std::uint32_t>((static_cast<std::uint64_t>(permille) << 32) / 1000);
}

// 形が崩れていないことを、コンパイル時に確認する
static_assert(sine(0) == 0);
static_assert(sine(0x40000000u) >= kFullScale - 1 && sine(0x40000000u) <= kFullScale);  // 補間の誤差は 1LSB まで
static_assert(sine(0xC0000000u) == -sine(0x40000000u));
static_assert(sine(0x20000000u) > 5'900'000 && sine(0x20000000u) < 5'940'000);  // sin(45°) × 2^23 ≈ 5.93M
static_assert(sine(0x80000000u - 1) >= 0 && sine(0x80000000u) <= 0);
static_assert(sawtooth(0) == -(1 << 23) && sawtooth(0xFFFFFFFFu) == kFullScale);
static_assert(triangle(0) == 0 && triangle(0x40000000u) == kFullScale && triangle(0xC0000000u) == -(1 << 23));
static_assert(square(0) == kFullScale && square(0x80000000u) == -kFullScale);

}  // namespace util::waveform
