![Overview](docs/overview.png)

# OmaDotfiles

Native Omarchy desktop application for managing dotfiles with a Git repository and Stow-style symlinks.

## Features

- **Omarchy presets & custom paths**: Track `hypr`, `omarchy` (shell, plugins, hooks, themes), terminals (`foot`, `ghostty`, `alacritty`, `kitty`), `bashrc`, `starship`, `git`, `tmux`, `lazygit`, `btop`, `uwsm/env.d`, or any custom path inside `$HOME`.
- **Live status & Git diff**: Inspect whether each dotfile is linked, modified, conflicted, unlinked, untracked, or missing, and preview pending Git diffs directly in the window.
- **Built-in Git workflow**: Commit, pull (`--rebase`), and push to your remote repository (e.g. GitHub) asynchronously.
- **Safe one-click deploy**: Deploy a single dotfile or all tracked dotfiles at once, with automatic timestamped backups (`.bak.YYYYMMDD-HHMMSS`) before replacing any existing file or folder.
- **Omarchy native**: Follows your Omarchy theme (light/dark palette), Hyprland window rounding, and system language live.

## Keyboard Shortcuts

| Key | Action |
| --- | --- |
| `↑` / `↓` or `J` / `K` | Select dotfile |
| `Space` | Track & link or deploy selected dotfile |
| `N` | Add custom dotfile path |
| `D` | Deploy all tracked dotfiles (with auto-backup on conflicts) |
| `C` | Commit pending Git changes |
| `P` | Push to remote (`origin`) |
| `L` | Pull from remote (`origin`) |
| `R` | Refresh status and diff |
| `S` | Open repository & remote settings |
| `?` | Show keyboard shortcuts |
| `Q` | Quit |

## Build & Install

```bash
bin/build
bin/test
cmake --install build --prefix ~/.local
```
