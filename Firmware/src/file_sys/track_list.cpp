#include "track_list.hpp"

#include <cstring>

namespace file_sys {
namespace {

constexpr std::size_t kMaxBufferSize = 0xFFFE;
constexpr std::size_t kOffsetBytes = sizeof(std::uint16_t);

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool equals_ignore_case(const char *a, const char *b) {
    for (; *a && *b; ++a, ++b) {
        if (lower(*a) != lower(*b)) return false;
    }
    return *a == *b;
}

// ASCII の大文字小文字を区別せず、UTF-8 のバイト順で比べる
int compare(const char *a, const char *b) {
    for (; *a && *b; ++a, ++b) {
        const unsigned char ca = static_cast<unsigned char>(lower(*a));
        const unsigned char cb = static_cast<unsigned char>(lower(*b));
        if (ca != cb) return ca < cb ? -1 : 1;
    }
    if (*a == *b) return 0;
    return *a ? 1 : -1;
}

bool is_audio(const char *name) {
    const char *dot = std::strrchr(name, '.');
    if (!dot) return false;
    ++dot;
    return equals_ignore_case(dot, "mp3") || equals_ignore_case(dot, "flac") || equals_ignore_case(dot, "wav");
}

}  // namespace

TrackList::TrackList(std::uint8_t *buf, std::size_t size)
    : buf_(buf), size_((size > kMaxBufferSize ? kMaxBufferSize : size) & ~std::size_t{1}) {}

void TrackList::clear() {
    used_ = 0;
    count_ = 0;
    truncated_ = false;
}

std::uint16_t TrackList::offset(std::size_t i) const {
    std::uint16_t v;
    std::memcpy(&v, buf_ + size_ - kOffsetBytes * (i + 1), kOffsetBytes);
    return v;
}

void TrackList::set_offset(std::size_t i, std::uint16_t value) {
    std::memcpy(buf_ + size_ - kOffsetBytes * (i + 1), &value, kOffsetBytes);
}

const char *TrackList::path(std::size_t i) const {
    if (i >= count_) return nullptr;
    return reinterpret_cast<const char *>(buf_ + offset(i));
}

bool TrackList::add(const char *path, unsigned len) {
    const std::size_t need = len + 1;
    if (used_ + need + kOffsetBytes * (count_ + 1) > size_) {
        truncated_ = true;
        return false;
    }
    std::memcpy(buf_ + used_, path, need);
    set_offset(count_, static_cast<std::uint16_t>(used_));
    used_ += need;
    ++count_;
    return true;
}

// 索引だけを挿入ソートする (文字列は動かさない)。ディレクトリ名を含むパス全体の降順
void TrackList::sort() {
    for (std::size_t i = 1; i < count_; ++i) {
        const std::uint16_t key = offset(i);
        const char *key_str = reinterpret_cast<const char *>(buf_ + key);
        std::size_t j = i;
        while (j > 0 && compare(reinterpret_cast<const char *>(buf_ + offset(j - 1)), key_str) < 0) {
            set_offset(j, offset(j - 1));
            --j;
        }
        set_offset(j, key);
    }
}

// path (長さ len) のディレクトリを調べる。path の終端は呼び出し後に元へ戻す
Error TrackList::walk(Fat32 &fs, char *path, unsigned len, unsigned depth) {
    Dir dir;
    Error e = fs.open_dir(len ? path : "/", dir);
    if (e != Error::kOk) return e;

    FileInfo info;
    while (!truncated_) {
        e = dir.read(info);
        if (e == Error::kNotFound) return Error::kOk;
        if (e != Error::kOk) return e;
        if (info.name[0] == '.') continue;

        const unsigned name_len = static_cast<unsigned>(std::strlen(info.name));
        const unsigned sep = len ? 1 : 0;
        if (len + sep + name_len > kMaxPathBytes) continue;
        if (sep) path[len] = '/';
        std::memcpy(path + len + sep, info.name, name_len + 1);
        const unsigned total = len + sep + name_len;

        if (info.is_dir) {
            if (depth < kMaxDepth && !equals_ignore_case(info.name, "System Volume Information")) {
                e = walk(fs, path, total, depth + 1);
                if (e != Error::kOk) return e;
            }
        } else if (is_audio(info.name)) {
            add(path, total);
        }
        path[len] = '\0';
    }
    return Error::kOk;
}

Error TrackList::scan(Fat32 &fs) {
    clear();
    char path[kMaxPathBytes + 1];
    path[0] = '\0';
    const Error e = walk(fs, path, 0, 0);
    if (e != Error::kOk) {
        clear();
        return e;
    }
    sort();
    return Error::kOk;
}

}  // namespace file_sys
