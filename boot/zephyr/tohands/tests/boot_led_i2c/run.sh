#!/bin/sh
# Builds and runs the boot LED's I2C test on the host, with the address and
# undefined-behaviour sanitizers where the compiler has them.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
cc=${CC:-cc}
flags="-std=c11 -O1 -g -Wall -Wextra -Werror"
if "$cc" -fsanitize=address,undefined -x c -o "$out/probe" - <<'C' 2>/dev/null; then
int main(void) { return 0; }
C
	flags="$flags -fsanitize=address,undefined -fno-sanitize-recover=all"
fi
# shellcheck disable=SC2086
"$cc" $flags -o "$out/boot_led_i2c_test" "$here/main.c" "$here/../../boot_led_i2c.c"
"$out/boot_led_i2c_test"
