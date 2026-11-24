<!-- clank-right
languages   = ["cpp", "javascript"]
conventions = "upstream"
-->

# This fork

This repository is a fork of upstream qBittorrent (github.com/qbittorrent/qBittorrent; the remote `origin`). The fork's work is on `prime`: an upstream release tag (`release-5.2.4` as of 2026-11) plus the fork's own commits. `git log --oneline release-5.2.4..prime` lists those commits, and each subject says what its commit changes. The fork's remotes are `gh` (github.com/ludios/qbittorrent) and `jo` (the user's Forgejo); push to them only when the user asks.

The user's machines get `qbittorrent` and `qbittorrent-nox` from the user's nixpkgs fork in `~/code/system/nixpkgs`. Its `pkgs/by-name/qb/qbittorrent/package.nix` fetches one commit of `prime` from github.com/ludios/qBittorrent (by `rev` and `hash`), and builds it against `libtorrent-rasterbar-2_0_x`, which is the user's libtorrent fork (ludios/libtorrent). Libtorrent 2.1 can't be used: it removed `storage_params::mapped_files`, which this qBittorrent uses. A new commit on `prime` therefore changes nothing on the user's machines until it is pushed to `gh` and that `package.nix` names it.

To move `prime` to a newer upstream release, rebase it onto that release's tag (the rules in "Using git safely" apply), then tag it, as was done after each earlier rebase (the existing `U-*` and `bien-*` tags show this):

	tagmyrebase --tag-upstream "U-{YMDN}" --tag-head "bien-{YMDN}" --branch-head bien

That adds a tag `U-<date>.<n>` on the release commit and a tag `bien-<date>.<n>` on the rebased `prime`, and points the branch `bien` at the rebased `prime`. So `git tag -l 'bien-*'` lists every earlier series of the fork's commits.

Keep each of the fork's changes small and in a commit of its own, so that `prime` rebases with few conflicts. Many of them are the user's preferences that upstream wouldn't take (for example, removing the WebUI's "Resume All" and "Pause All" menu items). Still, follow upstream's style (`CODING_GUIDELINES.md` and `uncrustify.cfg` for C++; for the WebUI, the eslint, stylelint, prettier and js-beautify setup in `src/webui/www/`), and change as few of upstream's lines as you can: each changed line can conflict in a later rebase.

Begin the subject of a commit that changes only the WebUI with `WebUI: `, as upstream's commits and the fork's earlier commits do.

# Before committing

Build qBittorrent (with the GUI, and with the WebUI that it serves) and its tests in the build environment of the system's nixpkgs package, so that the build uses the same libtorrent, and nix finds every dependency already built:

	nix-shell '<nixpkgs>' -A qbittorrent --run '
		cmake -B build -DCMAKE_BUILD_TYPE=Debug -DTESTING=ON &&
		cmake --build build --parallel &&
		cmake --build build --target check'

`<nixpkgs>` is the nixpkgs that the system was built from (`/var/nixpkgs`, through `NIX_PATH`). Don't use `nix-shell ~/code/system/nixpkgs` instead: that checkout is often ahead of the system, and then `nix-shell` first builds Qt and dozens of other packages from source.

Both the build and `check` must pass. From an empty `build/`, the two took 3 minutes on xclank in 2026-11. `build/` isn't in `.gitignore`, so it shows up as untracked in `git status`; it is build output, not a change that another session made. `-DGUI=OFF` builds `qbittorrent-nox` instead of `qbittorrent`.

For a change to the WebUI (`src/webui/www/`), also run the WebUI's tests, linters and formatters, as upstream's CI does in `.github/workflows/ci_webui.yaml`:

	cd src/webui/www
	pnpm install --lockfile=false --config.node-linker=hoisted
	pnpm --config.verify-deps-before-run=false test
	pnpm --config.verify-deps-before-run=false lint
	pnpm --config.verify-deps-before-run=false format

`test` and `lint` must pass, and `format` (which rewrites files in place) must not change any file. Why the options:

- `--lockfile=false`: upstream has no lockfile (its `package.json` asks for version `*` of each tool), so don't make one.
- `--config.node-linker=hoisted`: `eslint.config.mjs` imports the package `globals`, which `package.json` doesn't list, so ESLint finds it only in a hoisted `node_modules/` (the kind that npm makes).
- `--config.verify-deps-before-run=false`: without it, pnpm reinstalls `node_modules/` (unhoisted) before each script, and fails.

Because each tool's newest version is installed, a lint rule may fire on upstream's lines that the fork doesn't change; if so, ignore it.

As of 2026-11, three of the fork's own commits fail these checks, so these failures aren't yours:

- `check`: `TestUtilsMisc::testfriendlyUnitCompact` (in `test/testutilsmisc.cpp`) still expects the binary units that commit e30d0da48d6f replaced with decimal units.
- `lint`: `prefer-template` on `private/scripts/addtorrent.js` line 92, from commit ab6cfc170b4f.
- `format`: it splits the selector list that commit 61700362a3a8 added to `private/css/style.css` into one selector per line.
