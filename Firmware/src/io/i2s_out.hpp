#pragma once

#include <cstddef>
#include <cstdint>

// SPI2 の I2S 機能による送信 (MCU → TAC5212 DIN)。PB12=WS(FSYNC) / PB13=CK(BCLK) / PB15=SD(DIN)。
// ADC 側 (TAC5212 DOUT → PB5) の受信は I2S3 の io::I2sIn が行う。
// 形式は Philips I2S、32bit データ x 2ch (BCLK = 64 x fs)。
//
// ダブルバッファ: 内部に前半 (kFirst) / 後半 (kSecond) の 2 面を持ち、DMA1 ch5 がサーキュラで
// 順番に送信する。1 面を送り終えるたびに DMA 割り込み (ハーフ/コンプリート) が入り、
// 「書き換えてよい面」として記録される。アプリは別の面を送信中に poll() で面を受け取り、
// buffer() へサンプルを書いて commit() する。
//   使い方: init() → 両面を buffer()/commit() で埋める → start() → ループで poll()
//   kSlave : TAC5212 がコントローラ (tac5212::kControllerMode=true)。WS/CK は入力
//   kMaster: MCU が WS/CK を出力 (HCLK 分周のため誤差が出る。USB の 44.1kHz は 44.1176kHz になる)。
//            WS/CK は I2S3 (io::I2sIn) と TAC5212 (ターゲット構成) へも入る
namespace io {

// I2S の動作ロール。kSlave: WS/CK は外部 (TAC5212) からの入力、kMaster: MCU が WS/CK を出力する
enum class I2sRole : std::uint8_t { kSlave, kMaster };

// SPI2 の I2S 送信と DMA ダブルバッファを管理するクラス。インスタンスは 1 つだけ作ること。
class I2sOut {
public:
    // 送信バッファの面。kNone は「該当する面なし」(poll() の戻り値専用)
    enum class Half : std::uint8_t { kNone, kFirst, kSecond };

    static constexpr std::size_t kFramesPerHalf = 256;  // 1 面のフレーム数 (L/R 1 組 = 1 フレーム)
    static constexpr std::size_t kSamplesPerHalf = kFramesPerHalf * 2;  // 1 面のサンプル数 (L/R 合計)

    // ピン・クロック・DMA 割り込みを設定する。両面は無音で初期化される。
    // sample_rate_hz は kMaster のときだけ使う。インスタンスは 1 つだけ作ること
    // 引数: role = I2S のロール、sample_rate_hz = サンプリング周波数 (Hz、kMaster のときのみ使用。kSlave では無視)
    // 戻り値: true = 成功、false = kMaster でサンプリング周波数が 0 または分周比が範囲外
    bool init(I2sRole role, std::uint32_t sample_rate_hz = 192000);

    // 送信開始 (先頭は kFirst 面)。DMA と I2S を有効にする。
    // kSlave では WS (PB12) の立ち上がりを待ってから有効にする (先頭を左チャンネルに合わせる。最大 i2s_sync::kClockWaitMs)
    // 引数: なし
    // 戻り値: true = 開始した、false = すでに送信中、または kSlave で WS が来ない (止めたまま)
    bool start();

    // 送信停止。I2S・DMA を止めて割り込みフラグを消す。
    // 引数: なし
    // 戻り値: なし
    void stop();

    // 送信中か返す。
    // 引数: なし
    // 戻り値: true = start() 後で stop() 前
    bool running() const { return running_; }

    // 送り終えて書き換えてよい面を返す (なければ kNone)。呼ぶと通知は消える。
    // 割り込みで記録されるので、メインループのどこからでも呼べる (内部で割り込みを一瞬止める)。
    // 引数: なし
    // 戻り値: 書き換えてよい面 (両面が空いているときは kFirst を先に返す)。なければ Half::kNone
    Half poll();

    // 面の先頭 (L,R,L,R... の kSamplesPerHalf 個、24bit を上位に左詰めした 32bit)
    // 引数: h = 面 (kSecond 以外は kFirst 面として扱う)
    // 戻り値: その面のバッファ先頭 (kSamplesPerHalf 個の int32)
    std::int32_t *buffer(Half h) { return buf_[h == Half::kSecond ? 1 : 0]; }

    // buffer() へ書き終えたら呼ぶ。I2S のデータレジスタは 16bit 幅で上位 → 下位の順に
    // 書く必要があるため、DMA 用に各サンプルの上下 16bit を入れ替える
    // 引数: h = 書き終えた面
    // 戻り値: なし
    void commit(Half h);

    // 通知を取りこぼした (前の通知が未処理のまま次の通知が来た) 回数 = 書き込みが間に合わなかった回数
    // 引数: なし
    // 戻り値: init() からの取りこぼし回数
    std::uint32_t overruns() const { return overruns_; }

    // DMA 割り込みハンドラから呼ばれる (内部用)。割り込みコンテキストで、面の通知を記録してフックを呼ぶ。
    // 引数: なし
    // 戻り値: なし
    static void handle_irq();

    // 面の通知のたびに割り込みコンテキストから呼ばれるフックの型 (arg は set_irq_hook() で渡した値)
    using IrqHook = void (*)(void *arg);

    // フックを登録する。フックは面の通知のたびに割り込みコンテキストから呼ばれる (メインループが止まっていても
    // 音を出し続けたい用途)。フックの中で poll() / buffer() / commit() を使ってよい。nullptr で解除
    // 引数: hook = 呼び出す関数 (nullptr で解除)、arg = hook にそのまま渡す引数
    // 戻り値: なし
    void set_irq_hook(IrqHook hook, void *arg) {
        hook_arg_ = arg;
        hook_ = hook;
    }

private:
    IrqHook hook_ = nullptr;  // 面の通知ごとに割り込みから呼ぶフック
    void *hook_arg_ = nullptr;
    alignas(4) std::int32_t buf_[2][kSamplesPerHalf] = {};  // [0] = kFirst 面、[1] = kSecond 面
    volatile std::uint8_t pending_ = 0;  // bit0: 前半が空き、bit1: 後半が空き
    volatile std::uint32_t overruns_ = 0;  // 通知の取りこぼし回数 (割り込みで加算)
    I2sRole role_ = I2sRole::kSlave;       // init() で指定したロール
    bool running_ = false;
};

}  // namespace io
