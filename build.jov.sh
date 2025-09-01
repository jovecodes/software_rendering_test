set -e

# gcc -o neon_test ./neon_test.c
# ./neon_test

gcc -o software_renderer  -framework Cocoa -x objective-c ./main.c ./ceasy2.c ./ceasy_window2.c -g
./software_renderer
