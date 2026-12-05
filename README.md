# UNLUCK — Switch homebrew app

App homebrew (.nro) cho Nintendo Switch chạy Atmosphere: tải danh sách game
Việt hóa từ https://unluck.sinomate.com.vn/catalog.json, cài / cập nhật / gỡ
bản Việt hóa trực tiếp trên máy, không cần máy tính.

## Cách dùng

1. Chép `unluck.nro` vào thư mục `switch` trên thẻ SD.
2. Giữ **R** trong lúc mở một game bất kỳ để vào Homebrew Menu, chọn **UNLUCK**.
3. Chọn game → **A** để cài/cập nhật, **X** để gỡ, **Y** tải lại danh sách, **+** thoát.

Bản dịch được cài vào `atmosphere/contents/<Title ID>/romfs`, có file đánh dấu
`unluck.json` và manifest tại `sdmc:/switch/unluck/manifests/<Title ID>.txt`
để gỡ đúng những file đã cài, không đụng mod khác.

## Build

Build bằng GitHub Actions (container `devkitpro/devkita64`):
mỗi lần push, workflow cài portlibs `switch-curl switch-mbedtls switch-zlib`,
giải mã `icon.jpg` từ `icon.jpg.b64`, chạy `make` và đẩy `unluck.nro` +
`build.log` lên nhánh `ci-output`.

Build local (máy đã cài devkitPro):

```sh
export DEVKITPRO=/opt/devkitpro
dkp-pacman -S switch-curl switch-mbedtls switch-zlib
base64 -d icon.jpg.b64 > icon.jpg
make
```
