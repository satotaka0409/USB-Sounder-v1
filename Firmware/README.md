# USB-Sounder Firmware (WCH CH32V307RCT6 / QingKe V4F RISC-V)

## 必要なもの
`./develop.ps1` で CMake / Ninja (winget)、xPack GCC・wlink (`.tools/` へ展開) をまとめて整備できる (`-NoBuild` で整備のみ、既定でユーザーの PATH へ `.tools/` 内のツールを永続追加、`-NoUserPath` で追加しない)。手動で用意する場合は次のとおり。
- CMake 3.20+ / Ninja
- RISC-V GCC (`riscv-none-elf-gcc`、xPack riscv-none-elf-gcc 推奨。MounRiver Studio 付属品も可。接頭辞が違う場合は `-DCH32_TOOLCHAIN_PREFIX=riscv-none-embed-` など)
- 書き込み: WCH-LinkE + [wlink](https://github.com/ch32-rs/wlink) または MounRiver Studio / WCHISPTool

ベンダ SDK には依存せず、レジスタを直接操作する（`src/board.cpp`、`src/startup.S`、`ld/ch32v307.ld`）。

浮動小数点は単精度 FPU (hard-float, `-mabi=ilp32f`) を使い、割り込みは HPE (ハードウェア自動退避) を有効にしている。HPE は FPU レジスタを退避しないため、割り込みハンドラ内では float/double を使わない。ハンドラは `interrupt` 属性なしの通常関数で、`startup.S` の入口スタブから呼ばれる。

## ビルド
```powershell
cd Firmware
cmake --preset debug      # または release
cmake --build --preset debug
```
成果物: `build/<preset>/usb_sounder_fw.{elf,bin,hex}`

## 書き込み
```powershell
wlink flash build/release/usb_sounder_fw.bin
```

WCH-LinkE が無いときは、内蔵ブートローダ経由で UART (USART1、SoC 基板 J6) から書き込める。3.3V の USB-シリアル変換器を J6 にクロスで繋ぎ、ジャンパ J10 (BOOT0) を挿して SW6 でリセットし、WCHISPTool (シリアル) で `.bin` を書く。終わったら J10 を外して SW6 でリセットする。詳細は `.cursor/rules/CH32V307RCT6.mdc` の「UART 書き込み (BOOT0)」。

## リリース
1. [VERSION](VERSION) を更新してコミット
2. タグを作成して push: `git tag fw-v<VERSION>; git push origin fw-v<VERSION>`
3. GitHub Actions が Release ビルドを行い、`usb_sounder_fw-<VERSION>.bin/.hex/.elf` と `SHA256SUMS` を GitHub Release に添付

ローカルでの確認: `./release.ps1`（`dist/` に出力）

## 構成
- `src/version.h.in` → ビルド時に `USB_SOUNDER_FW_VERSION` / `USB_SOUNDER_FW_GIT_HASH` を生成
- メモリ: Flash 256KB / SRAM 64KB（RCT6 の工場出荷時設定）。オプションバイトで Flash/SRAM 配分を変えた場合は `ld/ch32v307.ld` の `FLASH_SIZE` / `RAM_SIZE` を合わせる
- stdio は USART1 (PA9 TX / PA10 RX, 115200bps)。USB は内蔵 USB-HS PHY を使う (外付け PHY は不要)
- ピン割り当ては `.cursor/rules/CH32V307RCT6.mdc` の「ピン表」が正 (回路図と PCB は CH32V305CCT6 からの変更待ち)。クロックは HSE 8MHz → PLL ×18 = 144MHz (`src/board.hpp` / `src/board.cpp`)。バス分周は PCLK1 = 36MHz、PCLK2 = 72MHz
