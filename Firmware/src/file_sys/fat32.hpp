#pragma once

// FAT32 / exFAT ファイルシステム (File / Dir / Fat32) の宣言。

#include <cstdint>

#include "block_device.hpp"

// FAT32 + VFAT (長いファイル名 / LFN) のファイルシステム。BlockDevice の上で動く。
// - セクタ 512 バイト、FAT 2 面、ヒープ不使用 (512 バイトのセクタキャッシュ 1 面のみ)
// - パスは UTF-8、区切りは '/'。名前の大文字小文字は ASCII の範囲で区別しない
// - 時刻は RTC が無いため固定値 (2024-01-01 00:00:00)
// - exFAT は読み込みのみ (マウント・ファイルの読み込み・ディレクトリ一覧・stat・空き容量)。
//   書き込み系 (kOpenWrite / mkdir / remove) は kDenied。format は FAT32 のみ
namespace file_sys {

// ファイルシステム操作のエラー値。
enum class Error : std::uint8_t {
    kOk,
    kIo,           // ブロックデバイスの読み書き失敗
    kNotMounted,   // マウントされていない
    kBadFs,        // FAT32 / exFAT として不正
    kTooSmall,     // format: 容量が FAT32 の最小 (約 33MB) 未満
    kNotFound,     // パスの要素が見つからない (Dir::read では終端)
    kExists,       // 作ろうとした名前がすでにある (ルートの mkdir も含む)
    kInvalidName,  // 名前が不正 (UTF-8 の誤り、使えない文字、末尾の空白 / '.'、長すぎるなど)
    kNoSpace,      // 空きクラスタ / ディレクトリエントリが無い
    kNotEmpty,     // 空でないディレクトリを remove しようとした
    kIsDir,        // ファイルのつもりの操作の対象がディレクトリ
    kNotDir,       // ディレクトリのつもりの操作の対象がファイル
    kDenied,       // 書き込み権限なしで書こうとした (読み込み権限なしの読み込み、exFAT への書き込みも含む)
    kInvalidArg,   // 引数が不正 (未オープンのファイル、範囲外のシークなど)
};

constexpr unsigned kMaxNameUtf8 = 255;  // 1 要素の最大バイト数

// open() のモード (OR で組み合わせる)
constexpr std::uint8_t kOpenRead = 1;
constexpr std::uint8_t kOpenWrite = 2;
constexpr std::uint8_t kOpenCreate = 4;    // 無ければ作成 (kOpenWrite 必須)
constexpr std::uint8_t kOpenTruncate = 8;  // 既存内容を破棄 (kOpenWrite 必須)
constexpr std::uint8_t kOpenAppend = 16;   // 開始位置を末尾にする (kOpenWrite 必須)

// ディレクトリ内のエントリの情報 (Dir::read() / Fat32::stat() の結果)。
struct FileInfo {
    char name[kMaxNameUtf8 + 1];  // UTF-8 (長すぎる場合は切り詰め)
    std::uint32_t size;           // ファイルサイズ (バイト)
    bool is_dir;
};

// ディレクトリ内の位置 (内部用)
struct DirCursor {
    std::uint32_t first = 0;    // ディレクトリの先頭クラスタ
    std::uint32_t cluster = 0;  // 現在のクラスタ
    std::uint32_t cl_idx = 0;   // 現在のクラスタが先頭から何番目か
    std::uint32_t index = 0;    // 32 バイトエントリ番号
    std::uint32_t contig = 0;   // exFAT の NoFatChain (クラスタが連続) ならそのクラスタ数。0 = FAT のチェーンをたどる
};

class Fat32;

// 開いたファイル。Fat32::open() で開き、使い終わったら close() を呼ぶ (書き込み内容をカードへ反映する)。
// 開いている間は、元の Fat32 が同じ位置にあってマウントされたままであること。
class File {
public:
    // 開いているかを返す。
    // 引数: なし
    // 戻り値: true = 開いている
    bool is_open() const { return fs_ != nullptr; }

    // ファイルサイズを返す。
    // 引数: なし
    // 戻り値: ファイルサイズ (バイト)
    std::uint32_t size() const { return size_; }

    // 現在の読み書き位置を返す。
    // 引数: なし
    // 戻り値: ファイル先頭からの位置 (バイト)
    std::uint32_t tell() const { return pos_; }

    // 現在位置から最大 len バイト読み、読んだ分だけ位置を進める (kOpenRead が必要)。
    // 引数: buf = 読み込み先 (出力、len バイト以上)、len = 読みたいバイト数、
    //       n = 読めたバイト数 (出力、EOF では 0。エラー時も、それまでに読めた分が入る)
    // 戻り値: Error::kOk = 成功、kDenied = 読み込み不可で開いている、kInvalidArg = 未オープン、その他 = 読み込みエラー
    Error read(void *buf, std::uint32_t len, std::uint32_t &n);

    // 現在位置へ len バイト書き、書いた分だけ位置を進める (kOpenWrite が必要。必要ならクラスタを割り当てる)。
    // ディレクトリエントリへの反映は flush() / close() で行う。
    // 引数: buf = 書き込む内容 (len バイト以上)、len = 書くバイト数、
    //       n = 書けたバイト数 (出力。エラー時も、それまでに書けた分が入る)
    // 戻り値: Error::kOk = 成功、kDenied = 書き込み不可で開いている、kInvalidArg = 未オープン、
    //         kNoSpace = 空きなし、その他 = 読み書きエラー
    Error write(const void *buf, std::uint32_t len, std::uint32_t &n);

    // 位置を移動する。
    // 引数: pos = ファイル先頭からの位置 (バイト。0 〜 size() の範囲)
    // 戻り値: Error::kOk = 成功、kInvalidArg = 範囲外または未オープン
    Error seek(std::uint32_t pos);

    // ディレクトリエントリ (サイズ等) とキャッシュをカードへ反映する。
    // 引数: なし
    // 戻り値: Error::kOk = 成功、kInvalidArg = 未オープン、その他 = 書き込みエラー
    Error flush();

    // flush() してからファイルを閉じる (エラーでも閉じた状態になる。未オープンなら何もしない)。
    // 引数: なし
    // 戻り値: flush() の結果 (未オープンなら Error::kOk)
    Error close();

private:
    friend class Fat32;
    Fat32 *fs_ = nullptr;            // nullptr = 未オープン
    std::uint32_t parent_ = 0;       // 親ディレクトリの先頭クラスタ
    std::uint32_t short_index_ = 0;  // 親内の短縮名エントリ番号
    std::uint32_t first_ = 0;        // 先頭クラスタ (0=未割り当て)
    std::uint32_t size_ = 0;         // ファイルサイズ (バイト)
    std::uint32_t pos_ = 0;          // 読み書き位置 (バイト)
    std::uint32_t cur_ = 0;          // pos_ 付近のクラスタ (0=未確定)
    std::uint32_t cur_idx_ = 0;      // cur_ がファイル内で何番目か
    std::uint32_t contig_ = 0;       // exFAT の NoFatChain ならクラスタ数。0 = FAT のチェーンをたどる
    std::uint8_t flags_ = 0;         // open() のモード (kOpen*)
    bool dirty_ = false;             // 先頭クラスタ / サイズが未反映
};

// 開いたディレクトリ。Fat32::open_dir() で開く (閉じる操作は無い)。
class Dir {
public:
    // 次のエントリを読む ("." と ".." は除く。LFN は結合済み)。
    // 引数: info = 読んだエントリの情報 (出力)
    // 戻り値: Error::kOk = 成功、kNotFound = 終端、kInvalidArg = 未オープン、その他 = 読み込みエラー
    Error read(FileInfo &info);

private:
    friend class Fat32;
    Fat32 *fs_ = nullptr;  // nullptr = 未オープン
    DirCursor cur_;
};

// FAT32 / exFAT ファイルシステム本体。1 つの BlockDevice に対し 1 つだけ使う。
class Fat32 {
public:
    // dev に FAT32 を作る (MBR + 1 パーティション、論理セクタ 512B、2 FAT)。全データは消える。
    // 引数: dev = 書き込み先のブロックデバイス、label = ボリュームラベル (最大 11 文字、nullptr で無し)
    // 戻り値: Error::kOk = 成功、kTooSmall = 容量不足、kIo = 書き込み失敗
    static Error format(BlockDevice &dev, const char *label = nullptr);

    // FAT32 または exFAT (読み込みのみ) をマウントする (MBR 付き / 無し両対応)。
    // 引数: dev = 対象のブロックデバイス (アンマウントまで有効であること)
    // 戻り値: Error::kOk = 成功、kIo = 読み込み失敗、kBadFs = FAT32 / exFAT として不正 (失敗時は未マウントのまま)
    Error mount(BlockDevice &dev);

    // キャッシュを書き戻してアンマウントする (未マウントなら何もしない)。
    // 引数: なし
    // 戻り値: Error::kOk = 成功、それ以外 = 書き戻しエラー (エラーでも未マウント状態になる)
    Error unmount();

    // カードが抜かれたとき用。キャッシュを書き戻さず、作業領域を未マウント状態に戻す (カードには触れない)。
    // 引数: なし
    // 戻り値: なし
    void abandon() { dev_ = nullptr; drop_cache(); }

    // マウント中かを返す。
    // 引数: なし
    // 戻り値: true = マウント中
    bool mounted() const { return dev_ != nullptr; }

    // ファイルを開く。
    // 引数: path = ファイルのパス (UTF-8、'/' 区切り)、flags = kOpen* の組み合わせ (kOpenRead か kOpenWrite が必須。
    //       kOpenCreate / kOpenTruncate / kOpenAppend は kOpenWrite が必須)、file = 開いた結果 (出力)
    // 戻り値: Error::kOk = 成功、kNotFound = 無い (kOpenCreate なし)、kIsDir = ディレクトリ、
    //         kInvalidArg = flags が不正、kDenied = exFAT で kOpenWrite、kInvalidName / kNotMounted / kNoSpace / kIo などのエラー
    Error open(const char *path, std::uint8_t flags, File &file);

    // ディレクトリを開く ("/" や "" はルート)。
    // 引数: path = ディレクトリのパス、dir = 開いた結果 (出力)
    // 戻り値: Error::kOk = 成功、kNotFound = 無い、kNotDir = ファイル、その他 = 読み込みエラー
    Error open_dir(const char *path, Dir &dir);

    // ディレクトリを 1 つ作る (親は存在すること)。
    // 引数: path = 作るディレクトリのパス
    // 戻り値: Error::kOk = 成功、kExists = すでにある、kNotFound / kNotDir = 親が無い、kDenied = exFAT、
    //         kInvalidName / kNotMounted / kNoSpace / kIo などのエラー
    Error mkdir(const char *path);

    // ファイルまたは空のディレクトリを削除する (ルートは不可)。
    // 引数: path = 削除対象のパス
    // 戻り値: Error::kOk = 成功、kNotFound = 無い、kNotEmpty = 空でないディレクトリ、
    //         kInvalidArg = ルート / "." / ".."、kDenied = exFAT、その他 = 読み書きエラー
    Error remove(const char *path);

    // ファイル / ディレクトリの情報を得る。
    // 引数: path = 対象のパス、info = 結果 (出力。ルートは name が空)
    // 戻り値: Error::kOk = 成功、kNotFound = 無い、その他 = 読み込みエラー
    Error stat(const char *path, FileInfo &info);

    // 空き容量を求める (FAT32 は FAT 全体、exFAT は割り当てビットマップ全体を走査するので時間がかかる)。
    // 引数: bytes = 空きバイト数 (出力)
    // 戻り値: Error::kOk = 成功、kNotMounted = 未マウント、kBadFs = exFAT のビットマップが無い、その他 = 読み込みエラー
    Error free_bytes(std::uint64_t &bytes);

    // キャッシュをカードへ書き出す。
    // 引数: なし
    // 戻り値: Error::kOk = 成功、kNotMounted = 未マウント、kIo = 書き込み失敗
    Error sync();

private:
    friend class File;
    friend class Dir;

    static constexpr unsigned kNameBuf = 260;  // LFN 最大 20 エントリ x 13 文字

    // ディレクトリエントリ (論理: FAT32 は LFN + 短縮名、exFAT は File / Stream / FileName のエントリセットを 1 つにまとめたもの)
    struct Entry {
        char16_t name[kNameBuf];     // UTF-16 の名前 (LFN があればそれ、無ければ短縮名から復元)
        std::uint16_t name_len;      // name の文字数
        std::uint8_t short11[11];    // 短縮名 (8.3、空白詰め 11 バイト。exFAT は空白のみ)
        std::uint8_t attr;           // 属性バイト (exFAT はディレクトリなら kAttrDir、それ以外は 0)
        std::uint32_t cluster;       // 先頭クラスタ
        std::uint32_t size;          // ファイルサイズ (バイト。exFAT は ValidDataLength を 0xFFFFFFFF で頭打ち)
        std::uint32_t contig;        // exFAT の NoFatChain ならクラスタ数。0 = FAT のチェーンをたどる
        std::uint32_t start_index;  // 先頭 (LFN があれば LFN の先頭) エントリ番号 (exFAT は File エントリ)
        std::uint32_t short_index;  // 短縮名エントリ番号 (ルートは kNoIndex。exFAT は File エントリ)
    };
    static constexpr std::uint32_t kNoIndex = 0xFFFFFFFF;  // 「無い」を表すエントリ番号 / キャッシュ LBA

    // セクタキャッシュ

    // セクタをキャッシュへ読み込む (すでに載っていれば何もしない)。変更済みのキャッシュは先に書き戻す。
    // 引数: lba = セクタ番号 (dev_ 先頭からの絶対位置)
    // 戻り値: キャッシュ (512 バイト) の先頭。次の load() / キャッシュ操作まで有効。失敗は nullptr
    std::uint8_t *load(std::uint32_t lba);

    // キャッシュを変更済みにする (load() で得たポインタへ書いたあとに呼ぶ)。
    // 引数: なし
    // 戻り値: なし
    void mark_dirty() { dirty_ = true; }

    // 変更済みのキャッシュをカードへ書く (FAT 領域なら全ての FAT 面へ書く)。
    // 引数: なし
    // 戻り値: Error::kOk = 成功 (変更が無い場合を含む)、kIo = 書き込み失敗
    Error flush_cache();

    // キャッシュを書き戻さずに破棄する。
    // 引数: なし
    // 戻り値: なし
    void drop_cache() { cache_lba_ = kNoIndex; dirty_ = false; }

    // FAT / クラスタ

    // クラスタの先頭セクタ番号を求める。
    // 引数: c = クラスタ番号 (2 以上)
    // 戻り値: そのクラスタの先頭セクタ (dev_ 先頭からの絶対位置)
    std::uint32_t cluster_lba(std::uint32_t c) const { return data_lba_ + (c - 2) * spc_; }

    // FAT のエントリ (チェーン上の次のクラスタ) を読む。
    // 引数: c = クラスタ番号、next = 次のクラスタ番号 (出力。0 = 空き、kEocMin 以上 = 終端。exFAT の終端・不良クラスタも kEoc にそろえる)
    // 戻り値: Error::kOk = 成功、kBadFs = c が範囲外、kIo = 読み込み失敗
    Error fat_get(std::uint32_t c, std::uint32_t &next);

    // FAT のエントリを書く (上位 4 ビットは保持。キャッシュ上のみで、書き戻しは flush_cache())。
    // 引数: c = クラスタ番号、value = 書く値 (下位 28 ビットのみ使う)
    // 戻り値: Error::kOk = 成功、kBadFs = c が範囲外、kIo = 読み込み失敗
    Error fat_set(std::uint32_t c, std::uint32_t value);

    // 空きクラスタを 1 つ確保して終端 (チェーンの末尾) にする (内容は 0 埋めしない)。
    // 引数: c = 確保したクラスタ番号 (出力)
    // 戻り値: Error::kOk = 成功、kNoSpace = 空きなし、その他 = FAT の読み書きエラー
    Error alloc_cluster(std::uint32_t &c);

    // クラスタのチェーンを先頭から終端まですべて空きに戻す。
    // 引数: c = 先頭クラスタ (範囲外なら何もしない)
    // 戻り値: Error::kOk = 成功、それ以外 = FAT の読み書きエラー
    Error free_chain(std::uint32_t c);

    // クラスタ全体を 0 で埋める (キャッシュは破棄される)。
    // 引数: c = クラスタ番号
    // 戻り値: Error::kOk = 成功、kIo = 書き込み失敗
    Error zero_cluster(std::uint32_t c);

    // ディレクトリ

    // カーソルを、ディレクトリの先頭から数えた index 番目のエントリへ向ける (実際の読み出しはしない)。
    // 引数: c = カーソル (出力)、first = ディレクトリの先頭クラスタ、index = エントリ番号、
    //       contig = exFAT の NoFatChain ならクラスタ数 (0 = FAT のチェーンをたどる)
    // 戻り値: なし
    void dir_seek(DirCursor &c, std::uint32_t first, std::uint32_t index, std::uint32_t contig = 0) const;

    // カーソル位置のエントリ (32 バイト) をキャッシュへ読む。
    // 引数: c = カーソル (入出力。クラスタ位置が進む)、extend = true ならチェーン末尾でクラスタを追加する、
    //       e = エントリの先頭 (出力。次のキャッシュ操作まで有効)
    // 戻り値: Error::kOk = 成功、kNotFound = 末尾を越えた (extend = false のとき)、その他 = 読み書きエラー / 空きなし
    Error dir_entry(DirCursor &c, bool extend, std::uint8_t *&e);

    // 次の有効エントリ (LFN 結合済み、削除済みとボリュームラベルは除く) を読む。
    // 引数: c = カーソル (入出力。読んだ次の位置に進む)、out = 読んだエントリ (出力)
    // 戻り値: Error::kOk = 成功、kNotFound = 終端、その他 = 読み込みエラー
    Error scan_next(DirCursor &c, Entry &out);

    // scan_next() の exFAT 版。File (0x85) + Stream Extension (0xC0) + File Name (0xC1) のエントリセットを読む。
    // 引数: c = カーソル (入出力。読んだ次の位置に進む)、out = 読んだエントリ (出力)
    // 戻り値: Error::kOk = 成功、kNotFound = 終端、その他 = 読み込みエラー
    Error scan_next_exfat(DirCursor &c, Entry &out);

    // ディレクトリから名前でエントリを探す (大文字小文字は ASCII のみ区別しない。8.3 の別名でも一致する)。
    // 引数: dir = ディレクトリの先頭クラスタ、dir_contig = dir の NoFatChain クラスタ数 (0 = FAT のチェーン)、
    //       name = UTF-16 の名前、len = name の文字数、out = 見つけたエントリ (出力)
    // 戻り値: Error::kOk = 見つかった、kNotFound = 無い、その他 = 読み込みエラー
    Error find(std::uint32_t dir, std::uint32_t dir_contig, const char16_t *name, unsigned len, Entry &out);

    // ディレクトリに同じ短縮名のエントリがあるか調べる。
    // 引数: dir = ディレクトリの先頭クラスタ、short11 = 短縮名 (11 バイト)、exists = あれば true (出力)
    // 戻り値: Error::kOk = 成功、それ以外 = 読み込みエラー
    Error short_exists(std::uint32_t dir, const std::uint8_t *short11, bool &exists);

    // 親ディレクトリに新しいエントリ (必要なら LFN エントリ付き) を作る。空きが無ければディレクトリを拡張する。
    // 引数: parent = 親ディレクトリの先頭クラスタ、leaf = 名前 (UTF-8、'/' を含まない)、attr = 属性バイト、
    //       cluster = 先頭クラスタ (0 = 未割り当て)、out = 作ったエントリ (出力。サイズは 0)
    // 戻り値: Error::kOk = 成功、kInvalidName = 名前が不正、kNoSpace = 空きなし、その他 = 読み書きエラー
    Error create_entry(std::uint32_t parent, const char *leaf, std::uint8_t attr,
                       std::uint32_t cluster, Entry &out);

    // パスを親ディレクトリと最後の要素に分ける (途中の要素はすべて存在するディレクトリであること)。
    // 引数: path = パス (UTF-8)、parent = 親ディレクトリの先頭クラスタ (出力)、
    //       parent_contig = 親の NoFatChain クラスタ数 (出力。0 = FAT のチェーン)、
    //       leaf = 最後の要素 (出力、kMaxNameUtf8 + 1 バイト以上。ルートなら空文字列)
    // 戻り値: Error::kOk = 成功、kNotMounted = 未マウント、kInvalidName = 名前が不正、kNotFound = 途中の要素が無い、
    //         kNotDir = 途中の要素がファイル、その他 = 読み込みエラー
    Error resolve_parent(const char *path, std::uint32_t &parent, std::uint32_t &parent_contig, char *leaf);

    // パスのエントリを探す (ルートも可)。
    // 引数: path = パス (UTF-8)、out = 見つけたエントリ (出力。ディレクトリの cluster は 0 のときルートにそろえる)、
    //       parent = 親ディレクトリの先頭クラスタ (出力。ルートでは 0)
    // 戻り値: Error::kOk = 成功、kNotFound = 無い、その他 = resolve_parent() と同じ
    Error lookup(const char *path, Entry &out, std::uint32_t &parent);

    // ディレクトリが空 ("." と ".." のみ) か調べる。
    // 引数: cluster = ディレクトリの先頭クラスタ、empty = 空なら true (出力)
    // 戻り値: Error::kOk = 成功、それ以外 = 読み込みエラー
    Error dir_is_empty(std::uint32_t cluster, bool &empty);

    // ファイル入出力 (File から呼ばれる)

    // pos を含むクラスタを f.cur_ に求める (チェーンをたどる)。
    // 引数: f = 対象のファイル (入出力。contig_ があればチェーンをたどらず連続とみなす)、pos = ファイル内の位置 (バイト)、
    //       alloc = true ならチェーンを延長 / 先頭クラスタを割り当てる (false で不足なら失敗)
    // 戻り値: Error::kOk = 成功、kBadFs = チェーンが不正または不足、kInvalidArg = 未割り当てで alloc = false、
    //         kNoSpace / kIo = 空きなし / 入出力エラー
    Error locate(File &f, std::uint32_t pos, bool alloc);

    // File::read() の実体。
    // 引数: f = 対象のファイル、buf = 読み込み先 (出力)、len = 読みたいバイト数 (残りサイズで切り詰める)、
    //       n = 読めたバイト数 (出力、呼び出し側が 0 にしておく)
    // 戻り値: Error::kOk = 成功、kDenied = 読み込み不可、その他 = 読み込みエラー
    Error file_read(File &f, void *buf, std::uint32_t len, std::uint32_t &n);

    // File::write() の実体。
    // 引数: f = 対象のファイル、buf = 書き込む内容、len = 書くバイト数、n = 書けたバイト数 (出力、呼び出し側が 0 にしておく)
    // 戻り値: Error::kOk = 成功、kDenied = 書き込み不可、その他 = 読み書きエラー / 空きなし
    Error file_write(File &f, const void *buf, std::uint32_t len, std::uint32_t &n);

    // File::flush() の実体。先頭クラスタ・サイズ・更新日付を親ディレクトリのエントリへ反映する (キャッシュ上のみ)。
    // 引数: f = 対象のファイル
    // 戻り値: Error::kOk = 成功 (変更が無い場合を含む)、それ以外 = 読み込みエラー
    Error file_flush(File &f);

    BlockDevice *dev_ = nullptr;  // マウント中のデバイス。nullptr = 未マウント
    std::uint32_t fat_lba_ = 0;   // FAT 1 面目の先頭セクタ
    std::uint32_t fat_size_ = 0;  // 1 面あたりのセクタ数
    std::uint32_t data_lba_ = 0;  // クラスタ 2 の先頭セクタ
    std::uint32_t root_cluster_ = 0;  // ルートディレクトリの先頭クラスタ
    std::uint32_t cluster_count_ = 0;  // データ領域のクラスタ数 (クラスタ番号は 2 〜 cluster_count_ + 1)
    std::uint32_t next_free_ = 2;  // 空きクラスタ探索の開始位置
    std::uint32_t spc_ = 0;        // クラスタあたりのセクタ数 (exFAT は最大 65536)
    std::uint8_t num_fats_ = 0;    // FAT の面数
    bool exfat_ = false;           // true = exFAT (読み込みのみ)

    std::uint8_t cache_[kSectorSize];     // セクタキャッシュ (1 面)
    std::uint32_t cache_lba_ = kNoIndex;  // cache_ の内容のセクタ番号。kNoIndex = 無効
    bool dirty_ = false;                  // cache_ が未書き込み
};

}  // namespace file_sys
