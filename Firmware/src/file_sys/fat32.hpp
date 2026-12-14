#pragma once

#include <cstdint>

#include "block_device.hpp"

// FAT32 + VFAT (長いファイル名 / LFN) のファイルシステム。
// - セクタ 512 バイト、FAT 2 面、ヒープ不使用 (512 バイトのセクタキャッシュ 1 面のみ)
// - パスは UTF-8、区切りは '/'。名前の大文字小文字は ASCII の範囲で区別しない
// - 時刻は RTC が無いため固定値 (2024-01-01 00:00:00)
namespace file_sys {

enum class Error : std::uint8_t {
    kOk,
    kIo,           // ブロックデバイスの読み書き失敗
    kNotMounted,
    kBadFs,        // FAT32 として不正
    kTooSmall,     // format: 容量が FAT32 の最小 (約 33MB) 未満
    kNotFound,
    kExists,
    kInvalidName,
    kNoSpace,
    kNotEmpty,
    kIsDir,
    kNotDir,
    kDenied,       // 書き込み権限なしで書こうとした
    kInvalidArg,
};

constexpr unsigned kMaxNameUtf8 = 255;  // 1 要素の最大バイト数

// open() のモード (OR で組み合わせる)
constexpr std::uint8_t kOpenRead = 1;
constexpr std::uint8_t kOpenWrite = 2;
constexpr std::uint8_t kOpenCreate = 4;    // 無ければ作成 (kOpenWrite 必須)
constexpr std::uint8_t kOpenTruncate = 8;  // 既存内容を破棄 (kOpenWrite 必須)
constexpr std::uint8_t kOpenAppend = 16;   // 開始位置を末尾にする

struct FileInfo {
    char name[kMaxNameUtf8 + 1];  // UTF-8 (長すぎる場合は切り詰め)
    std::uint32_t size;
    bool is_dir;
};

// ディレクトリ内の位置 (内部用)
struct DirCursor {
    std::uint32_t first = 0;    // ディレクトリの先頭クラスタ
    std::uint32_t cluster = 0;  // 現在のクラスタ
    std::uint32_t cl_idx = 0;   // 現在のクラスタが先頭から何番目か
    std::uint32_t index = 0;    // 32 バイトエントリ番号
};

class Fat32;

class File {
public:
    bool is_open() const { return fs_ != nullptr; }
    std::uint32_t size() const { return size_; }
    std::uint32_t tell() const { return pos_; }

    // 最大 len バイト読む。n に読めたバイト数 (EOF では 0)
    Error read(void *buf, std::uint32_t len, std::uint32_t &n);
    // len バイト書く。n に書けたバイト数
    Error write(const void *buf, std::uint32_t len, std::uint32_t &n);
    // 位置を移動 (ファイルサイズ以内)
    Error seek(std::uint32_t pos);
    // ディレクトリエントリ (サイズ等) とキャッシュをカードへ反映する
    Error flush();
    Error close();

private:
    friend class Fat32;
    Fat32 *fs_ = nullptr;
    std::uint32_t parent_ = 0;       // 親ディレクトリの先頭クラスタ
    std::uint32_t short_index_ = 0;  // 親内の短縮名エントリ番号
    std::uint32_t first_ = 0;        // 先頭クラスタ (0=未割り当て)
    std::uint32_t size_ = 0;
    std::uint32_t pos_ = 0;
    std::uint32_t cur_ = 0;          // pos_ 付近のクラスタ (0=未確定)
    std::uint32_t cur_idx_ = 0;      // cur_ がファイル内で何番目か
    std::uint8_t flags_ = 0;
    bool dirty_ = false;
};

class Dir {
public:
    // 次のエントリ ("." と ".." は除く)。終端で kNotFound
    Error read(FileInfo &info);

private:
    friend class Fat32;
    Fat32 *fs_ = nullptr;
    DirCursor cur_;
};

class Fat32 {
public:
    // dev に FAT32 を作る (MBR + 1 パーティション、論理セクタ 512B、2 FAT)。全データは消える。
    // label は最大 11 文字 (nullptr で無し)。
    static Error format(BlockDevice &dev, const char *label = nullptr);

    // FAT32 をマウントする (MBR 付き / 無し両対応)
    Error mount(BlockDevice &dev);
    Error unmount();
    // カードが抜かれたとき用。キャッシュを書き戻さず、作業領域を未マウント状態に戻す (カードには触れない)
    void abandon() { dev_ = nullptr; drop_cache(); }
    bool mounted() const { return dev_ != nullptr; }

    Error open(const char *path, std::uint8_t flags, File &file);
    Error open_dir(const char *path, Dir &dir);
    Error mkdir(const char *path);
    Error remove(const char *path);  // ファイル / 空ディレクトリ
    Error stat(const char *path, FileInfo &info);
    Error free_bytes(std::uint64_t &bytes);

    // キャッシュをカードへ書き出す
    Error sync();

private:
    friend class File;
    friend class Dir;

    // ディレクトリエントリ (論理: LFN + 短縮名を 1 つにまとめたもの)
    static constexpr unsigned kNameBuf = 260;  // LFN 最大 20 エントリ x 13 文字
    struct Entry {
        char16_t name[kNameBuf];
        std::uint16_t name_len;
        std::uint8_t short11[11];
        std::uint8_t attr;
        std::uint32_t cluster;
        std::uint32_t size;
        std::uint32_t start_index;  // 先頭 (LFN があれば LFN の先頭) エントリ番号
        std::uint32_t short_index;  // 短縮名エントリ番号 (ルートは kNoIndex)
    };
    static constexpr std::uint32_t kNoIndex = 0xFFFFFFFF;

    // セクタキャッシュ
    std::uint8_t *load(std::uint32_t lba);
    void mark_dirty() { dirty_ = true; }
    Error flush_cache();
    void drop_cache() { cache_lba_ = kNoIndex; dirty_ = false; }

    // FAT / クラスタ
    std::uint32_t cluster_lba(std::uint32_t c) const { return data_lba_ + (c - 2) * spc_; }
    Error fat_get(std::uint32_t c, std::uint32_t &next);
    Error fat_set(std::uint32_t c, std::uint32_t value);
    Error alloc_cluster(std::uint32_t &c);
    Error free_chain(std::uint32_t c);
    Error zero_cluster(std::uint32_t c);

    // ディレクトリ
    void dir_seek(DirCursor &c, std::uint32_t first, std::uint32_t index) const;
    Error dir_entry(DirCursor &c, bool extend, std::uint8_t *&e);
    Error scan_next(DirCursor &c, Entry &out);
    Error find(std::uint32_t dir, const char16_t *name, unsigned len, Entry &out);
    Error short_exists(std::uint32_t dir, const std::uint8_t *short11, bool &exists);
    Error create_entry(std::uint32_t parent, const char *leaf, std::uint8_t attr,
                       std::uint32_t cluster, Entry &out);
    Error resolve_parent(const char *path, std::uint32_t &parent, char *leaf);
    Error lookup(const char *path, Entry &out, std::uint32_t &parent);
    Error dir_is_empty(std::uint32_t cluster, bool &empty);

    // ファイル入出力 (File から呼ばれる)
    Error locate(File &f, std::uint32_t pos, bool alloc);
    Error file_read(File &f, void *buf, std::uint32_t len, std::uint32_t &n);
    Error file_write(File &f, const void *buf, std::uint32_t len, std::uint32_t &n);
    Error file_flush(File &f);

    BlockDevice *dev_ = nullptr;
    std::uint32_t fat_lba_ = 0;
    std::uint32_t fat_size_ = 0;  // 1 面あたりのセクタ数
    std::uint32_t data_lba_ = 0;
    std::uint32_t root_cluster_ = 0;
    std::uint32_t cluster_count_ = 0;
    std::uint32_t next_free_ = 2;  // 空きクラスタ探索の開始位置
    std::uint8_t spc_ = 0;         // クラスタあたりのセクタ数
    std::uint8_t num_fats_ = 0;

    std::uint8_t cache_[kSectorSize];
    std::uint32_t cache_lba_ = kNoIndex;
    bool dirty_ = false;
};

}  // namespace file_sys
