# VitaTrader4 0.4 with VitaMT4Engine development source

This is a partial, offline implementation. No release VPK is included. No broker authentication, network quotes or real execution exist in this tree. Do not enter credentials. All values and orders use synthetic data.

## Internal build

Install VitaSDK, libcurl with WebSockets (the VitaSDK package is built on mbedTLS, which is now linked), zstd, OpenSSL, CMake and libvita2d with dependencies. Export VITASDK and include its bin folder in PATH. The internal target uses VTRD00001, the same ID as 0.2.

    cmake -S . -B build
    cmake --build build
    unzip -t build/VitaTrader4.vpk

Install Python 3 with websockets 16, libcurl development headers with WSS support (tested with 8.14.1), Linux g++, OpenSSL development headers, openssl and coreutils. Run the host suite in a temporary directory. studytest.cpp checks each indicator against hand-computed values. The regression test creates and removes testslot.a, testslot.b and result.csv.

    bash verify.sh

The build log records the internal cross-build and host results. Host tests use graphics stubs. No physical device validation of launch, rendering, sleep, storage, touch or analog input has occurred. Leak detection was disabled due to host restrictions.

## Controls and scope

- L/R or touch a tab to navigate. Start and X saves and exits. Two alternating checksummed snapshots in ux0:data/VTRD00001 preserve quotes, chart settings, marks, accounts and history. Automatic save every 60 simulated minutes. Binary saves are specific to this version and ABI.
- Quotes uses Up/Down for symbol, X for chart, Square for ticket and Triangle for pause. Only EURUSD, GBPUSD and AUDUSD. Touch a quote to chart it.
- Chart supports drag and horizontal pinch, left stick pan and right stick vertical zoom. X cycles periods, Square styles, Triangle cycles twelve studies. MN30 is fixed at 30 days. Price overlays: SMA 20, Bollinger Bands 20/2, EMA 20 and Parabolic SAR 0.02/0.2. Lower pane: RSI 14, MACD 12/26/9 with signal and histogram, ATR 14, Stochastic 14/3/3 with %D, CCI 20, Williams %R 14 and Momentum 14 (MT4 ratio form), with reference levels. RSI and ATR use Wilder smoothing, EMAs are seeded with an SMA, and bands use population deviation as MT4 does. ATR and MACD are in points. Study history is limited to retained bars, so warm-up bars are left blank. Entry, initial stop and target lines appear when in view.
- Select opens chart or drawing mode. Use arrows to move, Triangle to cycle, X to set a point, Square to clear and Circle to leave. Trend, rectangle and Fibonacci take two points. Only one saved object per instrument and period. An alert clears after the first crossing. The notice disappears on button input.
- Ticket uses arrows for fields and values. Square cycles trailing distance and Triangle cycles pending expiry. A trail activates after reaching its distance in profit. Zero disables a level or expiry. Displayed risk is nominal stop distance times size. Zero without a stop means undefined risk. Submit then X again confirms.
- Positions allows edits and partial closes with X. Triangle then X closes and cancels everything in the selected practice account.
- History uses Triangle for a summary and cumulative realised P/L, Square there to write practice1.csv or practice2.csv in the data directory. Last 100 exits or cancellations only. Windows use simulated minutes. Accounts switches between two practice accounts with X.
- Both accounts use synthetic fixed spreads, 100000 units per lot and 1:100 leverage. A warning below 100% and forced closure at 50% margin level are simulator choices. No swaps, fees, slippage or currency conversion. One simulated minute per 60 active frames.

## Artwork

art/make_art.py draws the bubble icon, LiveArea background and startup image from the app palette and writes the 8-bit palette PNGs the Vita needs. It requires Pillow and macOS system fonts.

## Open work

Direct Exness MT4 access requires a compatible standalone client implementation and verification against an eligible server. Do not substitute generic prices or a hosted terminal. Before live enablement verify demo identity, quotes, order lifecycle, rejection, reconnect and duplicate protection. No real-money test is authorised by this build.

The Vita network stack is now initialised at launch and its status appears on the Accounts tab. No broker traffic is sent.

Also outstanding are broker discovery, account security, real history, additional instruments, custom studies and layouts, complete drawing editing, advanced execution tools, notification integration, accessibility and physical-device validation.
