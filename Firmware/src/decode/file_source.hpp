#pragma once

// decode::ByteSource を file_sys::File で実装するアダプタ。

#include "../file_sys/fat32.hpp"
#include "decoder.hpp"

namespace decode {

// file_sys::File (開いた状態) を ByteSource として使うアダプタ
class FileSource final : public ByteSource {
public:
    // 開いた File を包む。
    // 引数: file = 読み出し対象 (開いた状態。FileSource より長く生きていること)
    // 戻り値: なし
    explicit FileSource(file_sys::File &file) : file_(file) {}

    // 現在位置から最大 len バイトを読む。
    // 引数: buf = 読み込み先 (出力、len バイト以上)、len = 読みたいバイト数
    // 戻り値: 読めたバイト数 (0 = 終端またはエラー)
    std::size_t read(void *buf, std::size_t len) override {
        std::uint32_t n = 0;
        if (file_.read(buf, static_cast<std::uint32_t>(len), n) != file_sys::Error::kOk) return 0;
        return n;
    }

    // ファイル内の位置を移す。
    // 引数: pos = ファイル先頭からの絶対位置 (バイト)
    // 戻り値: true = 成功、false = 失敗
    bool seek(std::uint32_t pos) override { return file_.seek(pos) == file_sys::Error::kOk; }

    // 現在位置を返す。
    // 引数: なし
    // 戻り値: ファイル先頭からの現在位置 (バイト)
    std::uint32_t tell() const override { return file_.tell(); }

    // ファイルサイズを返す。
    // 引数: なし
    // 戻り値: ファイルサイズ (バイト)
    std::uint32_t size() const override { return file_.size(); }

private:
    file_sys::File &file_;
};

}  // namespace decode
