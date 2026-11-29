# dailylog

Small C CLI that stores a daily log in Google Sheets.

## Requirements

macOS:

```sh
xcode-select --install
brew install pkg-config curl openssl@3 cjson
```

If `make` cannot find a header, point pkg-config at Homebrew:

```sh
export PKG_CONFIG_PATH="$(brew --prefix openssl@3)/lib/pkgconfig:$(brew --prefix cjson)/lib/pkgconfig:$PKG_CONFIG_PATH"
```

Ubuntu/Debian:

```sh
sudo apt update
sudo apt install build-essential pkg-config libcurl4-openssl-dev libssl-dev libcjson-dev
```

Arch:

```sh
sudo pacman -S base-devel pkgconf curl openssl libcjson
```

## Build

```sh
make
```

Optional: `make install` copies the binary to `~/.local/bin`.

## Local files (not committed)

These files stay on each computer. Do not push them.

`config.json`:

```json
{
  "spreadsheet_id": "YOUR_SPREADSHEET_ID",
  "sheet_name": "Sheet1"
}
```

`credentials.json`:

```json
{
  "client_id": "YOUR_CLIENT_ID",
  "client_secret": "YOUR_CLIENT_SECRET"
}
```

In Google Cloud: enable the Google Sheets API, create an OAuth client of type
Desktop app, and add `http://127.0.0.1:9004` as an authorized redirect URI.
Share the spreadsheet with the Google account you sign in with.

Then authorize. This creates `token.json`:

```sh
./dailylog auth
```

`token.json` is also private and not committed. You can copy it from another
computer if you want to skip the browser login.

## First run

The first normal command asks for the previous row number and saves it in
`date.txt`. Row `N` uses `A<N>` for the date, `B<N>` for completed work, and
`C<N>` for tasks. `date.txt` is local state and is ignored by git.

## Commands

```sh
./dailylog help
./dailylog do "added new setup to list data"
./dailylog did "finished setup"
./dailylog show
./dailylog show -do
./dailylog show -did
```

- `do` appends to `C<N>`
- `did` appends to `B<N>`
- `show` prints both lists
- `show -do` prints only tasks
- `show -did` prints only completed work

If port 9004 is taken, set `DAILYLOG_OAUTH_PORT` and register the matching
redirect URI in Google Cloud.
