#pragma once

#include <cstdint>

#include "game_format.hpp"
#include "host_api.h"

// 外付け SPI Flash のゲームバンドルを読み、選んだゲームを RAM の固定番地へ読み込んで実行する。
// chips::w25q16 が初期化済みであること。Flash の読み出し中は SD カードにアクセスしないこと。
namespace game {

// ゲームバンドルの読み込みと実行。
class GameBundle {
public:
    // ヘッダ (マジック・ヘッダ CRC32・バージョン・ゲーム数・サイズ) とゲーム表を読んで検査する。
    // ゲーム表は各件の load_addr / size / bss_size / offset / entry_offset も検査する。data_crc32 は見ない。
    // 引数: なし
    // 戻り値: true = 有効なバンドルがある (count() が 1 以上)、false = 無い・不正 (count() は 0)
    bool init();

    // 読み込めたゲームの数を返す。
    // 引数: なし
    // 戻り値: ゲーム数 (init() が失敗したときは 0)
    unsigned count() const { return count_; }

    // ゲームの名前を返す。
    // 引数: index = ゲームの番号 (0 〜 count() - 1)
    // 戻り値: UTF-8 の名前 (NUL 終端。このオブジェクトが持つ領域を指す)。範囲外のときは空文字列
    const char *name(unsigned index) const { return index < count_ ? entries_[index].name : ""; }

    // index のゲームを RAM (kRamBase) へ読み込み、CRC32 を検証し、bss をゼロ埋めする。
    // 読み込みの間 Flash を読むので、SD カードにアクセスしないこと。
    // 引数: index = ゲームの番号 (0 〜 count() - 1)、entry = 出力 (成功したときだけ、エントリ関数を書く)
    // 戻り値: true = 成功、false = 範囲外の index / イメージの CRC32 不一致
    bool load(unsigned index, GameEntryFn &entry);

    // load() して実行する。ゲームが戻すまでブロックする。
    // 引数: index = ゲームの番号 (0 〜 count() - 1)、api = ゲームへ渡す API 表 (実行中は有効であること)
    // 戻り値: ゲームが戻した値。読み込みに失敗したら -1
    int run(unsigned index, const GameHostApi &api);

private:
    GameEntry entries_[kMaxGames] = {};  // init() で読んだゲーム表
    unsigned count_ = 0;                 // 有効なゲーム数
};

}  // namespace game
