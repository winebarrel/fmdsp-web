# fmdsp-web

A web version of [98fmplayer](https://github.com/takamichih/fmplayer), a PMD / FMP player for PC-98 music with an FMDSP-style display.
98fmplayer is compiled to WebAssembly with Emscripten and served as static assets from Cloudflare Workers.
Songs are played entirely in the browser; dropped files are never uploaded.

## Usage

- Drop a PMD (`.M` `.M2` `.MZ`) or FMP (`.OPI` `.OVI` `.OZI`) song onto the page, together with its PCM files (`.PPC` `.P86` `.PVI` `.PZI`) if it uses any.
- To play the rhythm part, drop a MAME-compatible `ym2608_adpcm_rom.bin` (8192 bytes). It is kept in the browser's IndexedDB. The ROM is not distributed with this site.
- Press `?` for the key bindings and `f` for fullscreen.

## Development

```sh
brew install emscripten   # CI uses Emscripten 7.0.4
git submodule update --init
npm ci
npm run dev               # make && wrangler dev
```

## Deployment

Pushing to `main` builds the site and deploys it with `wrangler deploy` (see `.github/workflows/ci.yml`).
The workflow uses the `production` environment and needs these secrets:

| Secret | Value |
|---|---|
| `CLOUDFLARE_API_TOKEN` | API token created from the "Edit Cloudflare Workers" template |
| `CLOUDFLARE_ACCOUNT_ID` | Cloudflare account ID |

To deploy by hand: `npm run deploy`.

## License

BSD 2-Clause. See [LICENSE](LICENSE).
98fmplayer is also BSD 2-Clause, Copyright (c) 2016, Takamichi Horikawa; its license is published as `LICENSE.fmplayer.txt` on the site.
