# PlatformIO extra script for the "pc" simulator environment.
# Operating-system-specific settings:
#   - Windows: the ICY metadata reader uses Winsock sockets, so link
#     against ws2_32.
#   - macOS: SDL2 is installed through Homebrew, outside the compiler's
#     default paths, so add its include and library directories.
# Linux needs no extra settings (SDL2 is usually installed under /usr).
Import("env")  # noqa: F821 (defined by PlatformIO)

import sys

if sys.platform == "win32":
    env.Append(LIBS=["ws2_32"])  # noqa: F821
elif sys.platform == "darwin":
    env.Append(CPPPATH=["/opt/homebrew/include", "/usr/local/include"])
    env.Append(LINKFLAGS=["-L/opt/homebrew/lib", "-L/usr/local/lib"])
