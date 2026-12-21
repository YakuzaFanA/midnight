# Midnight's engine in Rust

The part of Midnight that was written in Python (library scan, taste and mixes, stats, lyrics, covers, artist facts,
scrobbling, phone sync) as one DLL, `midnight_taste.dll`. The DJ stays in Python.

## Using it

Put the DLL next to `Midnight.exe`. The app then runs these jobs inside itself; without the DLL it starts Python as
before. Each job leaves a line in `engine.log` in the Midnight data folder.

| Export    | For                                                              |
|-----------|------------------------------------------------------------------|
| `mt_app`  | the desktop app: a script's arguments plus its input and output   |
| `mt_call` | one request in JSON, one answer in JSON (the comparisons use it)  |
| `mt_free` | frees an `mt_call` answer                                         |

## Code

`src/lib.rs` has the exports, `src/app.rs` the desktop app's jobs. Every other file is the Rust side of the Python
file with the same name, except `lists.rs` (mixes and the DJ set), `datafile.rs` (files and locks) and `web.rs`.

## Checking

    cargo build --release
    cargo test --release
    cargo clippy --release --all-targets
    cargo fmt --check
    python compare/app_compare.py

The scripts in `compare/` run the Python engine and the DLL on the same made-up data and fail on any difference.
They expect Midnight's source in `../Midnight-preAlpha/aimp-spotify-wt-audio`. Each script says at its top how to run
it. Nothing is sent over the network: web answers are made up.
