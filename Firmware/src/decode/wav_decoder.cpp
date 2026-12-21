// WAV デコーダの実装。RIFF のチャンクを辿り、PCM / float を 24bit 左詰めのステレオへ変換する。

#include "wav_decoder.hpp"

#include <cstring>

#include "arena.hpp"

namespace decode {

namespace {

constexpr std::size_t kBufSize = 2048;  // 入力バッファ。1 フレーム (最大 8B) の倍数にする

constexpr std::uint16_t kFormatPcm = 1;  // WAVE_FORMAT_PCM
constexpr std::uint16_t kFormatFloat = 3;  // WAVE_FORMAT_IEEE_FLOAT
constexpr std::uint16_t kFormatExtensible = 0xFFFE;  // WAVE_FORMAT_EXTENSIBLE (実際の形式は SubFormat GUID の先頭)

// リトルエンディアンの 16bit 値を読む。
// 引数: p = 2 バイト以上の読み出し元 (アライン不要)
// 戻り値: 読んだ値
inline std::uint16_t le16(const std::uint8_t *p) { return static_cast<std::uint16_t>(p[0] | (p[1] << 8)); }

// リトルエンディアンの 32bit 値を読む。
// 引数: p = 4 バイト以上の読み出し元 (アライン不要)
// 戻り値: 読んだ値
inline std::uint32_t le32(const std::uint8_t *p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

}  // namespace

// 読み出し用の作業データ。Arena 上に 1 つだけ確保する。
struct WavDecoder::Impl {
    std::uint32_t data_start;  // data チャンクの本体の先頭 (ファイル先頭からのバイト位置)
    std::uint64_t remain;  // 残りフレーム数
    std::uint32_t frame_bytes;  // 1 フレームのバイト数 (チャンネル数 x ビット数 / 8)
    std::uint16_t format;  // kFormatPcm / kFormatFloat
    std::uint16_t bits;  // 1 サンプルのビット数 (8 / 16 / 24 / 32)
    std::uint8_t buf[kBufSize];  // 入力バッファ
};

bool WavDecoder::open(ByteSource &src) {
    close();
    Arena::reset();

    std::uint8_t h[12];
    if (!src.seek(0) || src.read(h, sizeof h) != sizeof h || std::memcmp(h, "RIFF", 4) != 0 ||
        std::memcmp(h + 8, "WAVE", 4) != 0)
        return false;

    std::uint16_t format = 0, ch = 0, bits = 0;
    std::uint32_t rate = 0;
    bool have_fmt = false;
    std::uint32_t pos = 12;
    for (;;) {  // RIFF ヘッダの次から、チャンクを順に辿って fmt と data を探す
        std::uint8_t c[8];
        if (!src.seek(pos) || src.read(c, sizeof c) != sizeof c) return false;
        const std::uint32_t len = le32(c + 4);
        pos += 8;
        if (std::memcmp(c, "fmt ", 4) == 0) {
            std::uint8_t f[26];
            if (len < 16) return false;
            const std::size_t want = len < sizeof f ? len : sizeof f;
            if (src.read(f, want) != want) return false;
            format = le16(f);
            ch = le16(f + 2);
            rate = le32(f + 4);
            bits = le16(f + 14);
            if (format == kFormatExtensible) {
                if (want < 26) return false;
                format = le16(f + 24);  // SubFormat GUID の先頭 2 バイト
            }
            have_fmt = true;
        } else if (std::memcmp(c, "data", 4) == 0) {
            if (!have_fmt) return false;
            const bool pcm_ok = format == kFormatPcm && (bits == 8 || bits == 16 || bits == 24 || bits == 32);
            const bool float_ok = format == kFormatFloat && bits == 32;
            if ((!pcm_ok && !float_ok) || ch < 1 || ch > 2 || rate == 0) return false;

            void *mem = Arena::alloc(sizeof(Impl));
            if (!mem) return false;
            impl_ = static_cast<Impl *>(mem);
            impl_->format = format;
            impl_->bits = bits;
            impl_->frame_bytes = static_cast<std::uint32_t>(ch) * (bits / 8);
            impl_->data_start = pos;
            std::uint32_t bytes = len;
            if (pos + bytes > src.size() || bytes == 0) bytes = src.size() - pos;  // 壊れた/ストリーミング用のサイズ
            total_ = bytes / impl_->frame_bytes;
            impl_->remain = total_;
            src_ = &src;
            hz_ = rate;
            channels_ = ch;
            return src.seek(pos);
        }
        pos += len + (len & 1);  // チャンクは偶数境界
        if (pos >= src.size()) return false;
    }
}

void WavDecoder::close() {
    impl_ = nullptr;
    src_ = nullptr;
    hz_ = channels_ = 0;
    total_ = 0;
}

std::size_t WavDecoder::read_frames(std::int32_t *out, std::size_t frames) {
    if (!impl_) return 0;
    Impl &m = *impl_;
    const std::size_t fb = m.frame_bytes;
    const bool stereo = channels_ == 2;
    std::size_t n = 0;
    while (n < frames && m.remain) {
        std::size_t want = (frames - n < m.remain) ? frames - n : static_cast<std::size_t>(m.remain);
        if (want > kBufSize / fb) want = kBufSize / fb;
        const std::size_t got = src_->read(m.buf, want * fb) / fb;
        if (got == 0) {
            m.remain = 0;
            break;
        }
        const std::uint8_t *p = m.buf;
        for (std::size_t i = 0; i < got; ++i) {
            std::int32_t s[2];
            for (std::uint32_t c = 0; c < channels_; ++c) {
                std::int32_t v;
                switch (m.bits) {
                    case 8: v = (static_cast<std::int32_t>(p[0]) - 128) << 24; break;
                    case 16: v = static_cast<std::int32_t>(static_cast<std::uint32_t>(le16(p)) << 16); break;
                    case 24:
                        v = static_cast<std::int32_t>((static_cast<std::uint32_t>(p[0]) << 8) |
                                                      (static_cast<std::uint32_t>(p[1]) << 16) |
                                                      (static_cast<std::uint32_t>(p[2]) << 24));
                        break;
                    default:
                        if (m.format == kFormatFloat) {
                            float f;
                            std::memcpy(&f, p, 4);
                            f *= 8388608.0f;
                            v = f >= 8388607.0f ? 8388607 : (f <= -8388608.0f ? -8388608 : static_cast<std::int32_t>(f));
                            v = static_cast<std::int32_t>(static_cast<std::uint32_t>(v) << 8);
                        } else {
                            v = static_cast<std::int32_t>(le32(p));
                        }
                        break;
                }
                // 出力は 24bit 左詰め (下位 8bit は 0)
                s[c] = static_cast<std::int32_t>(static_cast<std::uint32_t>(v) & 0xFFFFFF00u);
                p += m.bits / 8;
            }
            out[(n + i) * 2] = s[0];
            out[(n + i) * 2 + 1] = stereo ? s[1] : s[0];
        }
        n += got;
        m.remain -= got;
    }
    return n;
}

bool WavDecoder::seek(std::uint64_t frame) {
    if (!impl_ || frame > total_) return false;
    Impl &m = *impl_;
    if (!src_->seek(m.data_start + static_cast<std::uint32_t>(frame * m.frame_bytes))) return false;
    m.remain = total_ - frame;
    return true;
}

}  // namespace decode
