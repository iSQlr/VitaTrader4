# VitaTrader4 0.6 with VitaMT4Engine development source

This is a partial, offline implementation. No release VPK is included. No broker authentication, network quotes or real execution exist in this tree. Do not enter credentials. All values and orders use synthetic data.

## Internal build

Install VitaSDK, libcurl with WebSockets (the VitaSDK package is built on mbedTLS, which is now linked), zstd, OpenSSL, CMake and libvita2d with dependencies. Export VITASDK and include its bin folder in PATH. The internal target uses VTRD00001, the same ID as 0.2.

    cmake -S . -B build
    cmake --build build
    unzip -t build/VitaTrader4.vpk

Install Python 3 with websockets 16, libcurl development headers with WSS support (tested with 8.14.1), Linux g++, OpenSSL development headers, openssl and coreutils. Run the host suite in a temporary directory. studytest.cpp checks each indicator against hand-computed values. The regression test creates and removes testslot.a, testslot.b and result.csv.

    bash verify.sh

The build log records the internal cross-build and host results. Host tests use graphics stubs. No physical device validation of launch, rendering, sleep, storage, touch or analog input has occurred. Leak detection was disabled due to host restrictions.

## Look

The interface follows the Astro UX Design System dark theme, using the colour tokens from @astrouxds/tokens 1.14: base #101923, surfaces #1b2d3e, selected rows #1c3f5e with an accent bar, interactive blue #4dacff and the Astro status colours. A global status bar shows the app name, practice account, Astro status symbols for SIM, NET, SAVE and ALERT (circle normal, ring standby, square caution, diamond serious, downward triangle critical), the simulated clock and equity. Tabs are blue text with a 4 px bar under the selected tab. Rising prices use the Astro normal green and falling prices the critical red. The system PGF font replaces Astro's Roboto.

tools/preview.cpp and tools/preview.py render every screen to PNG on the host for layout checks; text uses a system font, so spacing is approximate.

## Controls and scope

- L/R or touch a tab to navigate. Start and X saves and exits. Two alternating checksummed snapshots in ux0:data/VTRD00001 preserve quotes, chart settings, marks, accounts and history. Automatic save every 60 simulated minutes. Binary saves are specific to this ABI. Saves from 0.3 and 0.4 are upgraded on load; the three new symbols start with fresh history.
- Quotes uses Up/Down for symbol, X for chart, Square for ticket and Triangle for pause. Six symbols: EURUSD, GBPUSD, AUDUSD, USDCAD, USDCHF and EURGBP. Touch a quote to chart it.
- Chart supports drag and horizontal pinch, left stick pan and right stick vertical zoom. X cycles periods, Square styles, Triangle cycles twelve studies. MN30 is fixed at 30 days. Price overlays: SMA 20, Bollinger Bands 20/2, EMA 20 and Parabolic SAR 0.02/0.2. Lower pane: RSI 14, MACD 12/26/9 with signal and histogram, ATR 14, Stochastic 14/3/3 with %D, CCI 20, Williams %R 14 and Momentum 14 (MT4 ratio form), with reference levels. RSI and ATR use Wilder smoothing, EMAs are seeded with an SMA, and bands use population deviation as MT4 does. ATR and MACD are in points. Study history is limited to retained bars, so warm-up bars are left blank. Entry, initial stop and target lines appear when in view.
- Select opens chart or drawing mode. Use arrows to move the cursor and X to set a point. Trend, rectangle and Fibonacci take two points. Each instrument and period keeps up to 8 drawings. Triangle cycles the tool. Square selects the next drawing (highlighted white), then none; with one selected, X redraws it and Triangle deletes it. Circle leaves. An alert line is labelled ALERT, fires once when price touches it, then is removed, and also sends a Vita system notification (not yet verified on hardware).
- Ticket uses arrows for fields and values. Square cycles trailing distance and Triangle cycles pending expiry. A trail activates after reaching its distance in profit. Zero disables a level or expiry. Displayed risk is stop distance times size, converted to USD. Zero without a stop means undefined risk. Submit then X again confirms.
- Positions opens a position with X to edit levels, close part of it, close it, or reverse it (close and open the same size the other way with the same stop and target; if margin rejects the new order the close still stands and a notice says so). Triangle opens bulk close: everything, profitable positions, losing positions, or everything on the highlighted order's symbol.
- History uses Triangle for a summary and cumulative realised P/L, Square there to write practice1.csv or practice2.csv in the data directory. Last 100 exits or cancellations only. Windows use simulated minutes. Accounts switches between two practice accounts with X. Triangle there opens Broker credentials. Square turns on a high-contrast theme: black background, blue for rising and orange for falling (distinct with red-green colour blindness), and hollow falling candles so direction does not rely on colour.
- Both accounts use synthetic fixed spreads, 100000 units per lot and 1:100 leverage. A warning below 100% and forced closure at 50% margin level are simulator choices. P/L and margin are converted to USD: USDCAD and USDCHF through their own rate, EURGBP through GBPUSD (margin through EURUSD). No swaps, fees or slippage. One simulated minute per 60 active frames.

## Artwork

art/make_art.py draws the bubble icon, LiveArea background and startup image from the app palette and writes the 8-bit palette PNGs the Vita needs. It requires Pillow and macOS system fonts.

## Open work

Direct Exness MT4 access requires a compatible standalone client implementation and verification against an eligible server. Do not substitute generic prices or a hosted terminal. Before live enablement verify demo identity, quotes, order lifecycle, rejection, reconnect and duplicate protection. No real-money test is authorised by this build.

The Vita network stack is now initialised at launch and its status appears on the Accounts tab. No broker traffic is sent.

- Broker credentials (Accounts, Triangle) has fields for server, login, password and passphrase, entered with the system keyboard (password mode for secrets). Save to vault encrypts them into ux0:data/VTRD00001/vault.bin with the passphrase and this Vita's ID, then clears the password and passphrase from memory. Unlock vault decrypts them into memory; three wrong passphrases start an increasing wait. Forget erases the file after a second X. Nothing is sent anywhere: there is no broker connection.

Also outstanding are broker discovery, real history and physical-device validation. A larger-text mode is not included because the built-in PGF font layout is fixed-size.
