# Saber PKG ROM Launcher

PKG and ROM catalog frontend tile for PS5.

- PS5 homebrew tile (ps5link), made 2026-12-29.
- Built and verified locally 2026-12-29; not installed yet. Catalog only: a tile cannot launch games by itself.
- No game files are included in this repo. Use your own copies.

## Use

Launch the tile on a jailbroken PS5. It shows a notification with a
web address like `http://<your-ps5-ip>:<port>`. Open that address in a
browser on the same network.

Close the app fully before opening another homebrew tile.

## Build

ps5link title, build with -DAPP=2. prospero-clang + ps5link link_real, signed eboot.

Built by Richard (Saber) with Saber (Muse) as contributor.

## License and credits

- Richard (Saber) - author
- Saber (Muse) - contributor, build and code help
- Based on the PKG/ROM Launcher idea from PS3 homebrew; this tile is an original catalog frontend.

This is independent homebrew and is not affiliated with Sony.

## Community

- Discord server: https://discord.gg/kxjXMva2NG
- Discord: unosdoppleganger
- GitHub: https://github.com/richard1222
