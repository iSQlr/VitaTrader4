# VitaTrader4 0.95

A trading app for the PS Vita that connects straight to a broker, with no PC, bridge or hosted terminal:

- **cTrader** (new in 0.9), for example an **IC Markets cTrader account**. It uses Spotware's public, documented Open API over a secure WebSocket.
- **OANDA** v20, over HTTPS.
- **Practice simulator**: offline, synthetic prices. It shows whenever you are signed out, and the header always says which mode you are in.

**What a broker connection does:** live prices, the account summary, chart candles, open positions, pending orders and closed trades come from the broker, and orders, stop loss and take profit changes, closes and cancels go to it. This build **sends orders to demo accounts only**. A live account can sign in read-only, to watch prices and balances.

**Instruments:** EUR/USD, GBP/USD, AUD/USD, USD/CAD, USD/CHF, EUR/GBP, USD/JPY, NZD/USD, EUR/JPY, GBP/JPY, Gold and the Nasdaq 100. On Markets, press △ to choose which ones are shown. Each instrument keeps its own price decimals and contract size (gold: 100 oz a lot; Nasdaq: one contract a lot, called USTEC at IC Markets).

**Not MT4 or MT5.** VitaTrader4 does not connect to Exness or any MetaTrader server: MetaQuotes publishes no client interface for them.

**Not yet run on a Vita.** Everything below has been tested on a Mac only (see BUILD-RESULTS.txt). Treat 0.95 as a demo-account build until it has been checked on hardware.

![Markets](docs/screenshots/markets.png)
![Instruments](docs/screenshots/instruments.png)
![Chart](docs/screenshots/chart.png)
![Broker sign-in](docs/screenshots/broker-sign-in.png)
![History](docs/screenshots/history.png)
![EA](docs/screenshots/ea.png)
![Backtest](docs/screenshots/backtest.png)

## Look

The app is drawn with the **Astro UI kit** (vendored in `third_party/astro`, MIT), the kit VitaStream uses. That gives it VitaStream's look:

- dusk background with the Figtree font
- L/R tabs with a pill under the current tab, and the clock and battery in the header
- rounded cards and lists, where the focused row lifts
- PlayStation button glyphs in the footer; tap a glyph to press that button
- a system-style confirm dialog and toasts

Touch works throughout: tap tabs, rows and hints, swipe between tabs, and drag the chart to pan.

## Signing in to cTrader (IC Markets)

cTrader's Open API is used through your own application, registered once with Spotware:

1. Make sure your IC Markets account is a **cTrader** account (MT4 and MT5 accounts can't use this API). A cTrader demo account works.
2. Sign in at **openapi.ctrader.com** with your cTrader ID and create an application under **Applications**. Spotware reviews new applications and emails you; once it is approved you have a **client ID** and **client secret**.
3. On the same page, press **Playground**, choose the trading scope and **Get token**. This gives an **access token** (valid about 30 days) for your own accounts.
4. Put these lines in a text file and copy it to `ux0:data/VTRD00001/token.txt` (for example with VitaShell's FTP):

       client_id=...
       client_secret=...
       access_token=...
       account=5123456

   `account` is your cTrader account number; leave the line out to use the token's first demo account.
5. On the Vita: **Account**, △ **Broker sign-in**, then **Import sign-in file**. The file is overwritten and deleted after it is read. Leave **Broker** on cTrader and **Environment** on Demo, and choose **Sign in**.
6. Optional: set a **Passphrase** (6+ characters) and **Save to vault**. Everything is encrypted with AES-256-GCM, keyed from your passphrase and bound to this Vita. Next time: Passphrase, **Unlock vault**, **Sign in**.

When the access token expires, get a new one from the Playground and import it again.

### How the cTrader connection behaves

- **Connection:** one WebSocket to `demo.ctraderapi.com:5036` (or `live.`), TLS checked against the bundled CA list.
- **Prices:** prices stream in as they change.
- **Account refresh:** positions, orders and P/L refresh every 3 seconds.
- **Heartbeat:** sent every 10 seconds.
- **Volumes:** follow the broker's own lot size, minimum and step per instrument. An order below the minimum is refused before anything is sent.
- **Orders are never resent:**
  - Each order is labelled with its client ID.
  - If no reply comes within 20 s, the account is reconciled and the order or position is looked up by that label.
  - If the connection drops mid-order, the app says the outcome is unknown, and asks you to check positions before trying again.
- **Reconnects:** a dropped connection reconnects with backoff. Refused credentials or a revoked token stop it until you sign in again.

## Signing in to OANDA

OANDA does not accept clients from every country (South Africa, for example). Where it does, set **Broker** to OANDA on the sign-in screen; only the API token is needed.


1. Open a free practice account at oanda.com.
2. In OANDA's account portal, open **Manage API Access** and generate a personal access token. The same token works for v20.
3. Get the token onto the Vita, either way:
   - **Recommended:** put the token on the first line of `ux0:data/VTRD00001/token.txt`, then choose **Import sign-in file**. The file is deleted after it is read.
   - Or choose **API token** and type it with the system keyboard.
4. Leave **Environment** on Demo and choose **Sign in**. **Account number** can stay blank: the token's first account is used and filled in.
5. Optional: set a **Passphrase** (6+ characters) and choose **Save to vault**. The environment, account ID and token are encrypted with AES-256-GCM. The key is derived from your passphrase with PBKDF2, and the vault is bound to this Vita's ID. Next time, enter the passphrase, choose **Unlock vault**, then **Sign in**.

### How the OANDA connection behaves

- **Polling:** prices refresh about once a second; the account, trades and orders every 3 seconds; the open chart's candles every 15 seconds.
- **Trust:** every request goes over TLS, checked against the bundled Mozilla CA list (`assets/cacert.pem`). The client never follows redirects.
- **Connection loss:** the app reconnects with a randomised backoff from 1 s up to 60 s. It waits while Wi-Fi is off. If OANDA refuses the token, it stops trying until you sign in again.
- **Orders are never resent:**
  - Every order carries a client ID.
  - If the reply is lost, the app looks the order up by that ID once and reports what OANDA has.
  - If even that is unknown, it tells you to check open trades before trying again.
- **Bulk close:** on OANDA, "Close several" closes one matching trade per press, so each close is confirmed separately.
- **Practice-only tools:** the drawing tools and the History report use the simulator's bar numbering, so they apply to the practice chart only.

## EA (EZ Quantum Scalper strategies)

The **EA** tab trades by itself using the strategies, risk profiles and trade management from the EZ Quantum Scalper specification (CLAUDE.md). It runs on the practice simulator, or on a broker **demo** account while you are signed in (for example your IC Markets cTrader demo). It never trades a live account.

**No strategy here is promised to make money.** The specification's own earlier research found every candidate losing after costs. Backtest first, then forward-test on demo.

### Strategies

All except Adaptive momentum run on completed M1 bars. A signal on one bar trades at the next bar's open. M5 and M15 values come from completed M1 bars only. SELL is the exact mirror of BUY, with RSI thresholds reflected about 50.

| Strategy | Entry | Stop / target / hold |
|---|---|---|
| Trend scalping | M15 close above EMA 200, M5 EMA 50 above EMA 200, M1 EMA 9 crossing above EMA 21, RSI 50-70, ADX above 20, bullish candle | 1.2 ATR / 2 ATR / 15 min |
| Liquidity sweep | A candle breaks the 20-bar low and closes back above it, with a lower wick of at least 1.5x the body and RSI crossing back above 30; entry on the first break of its high within 3 candles | sweep low - 0.2 ATR / 2R |
| EMA pullback | EMA 20 > 50 > 200; a dip into the EMA 20-50 zone within 5 bars; a bullish close back above EMA 20 with RSI above 50 | 10-bar swing low / 2R |
| Bollinger reversion | Close below the 20/2 lower band with RSI under 30 and ADX under 20, then the next close back inside | 1.5 ATR / middle band |
| Breakout retest | Bullish close above the 20-bar high with a body over 1.2 ATR; within 5 bars a retest within 0.2 ATR and a bullish close above the level | retest low / 2R |
| Adaptive momentum | Live ticks: at least 70% of the last 20 midpoint moves up, positive velocity and acceleration, tick rate above its recent baseline, M1 EMA 9 above EMA 21, spread within limit, expected move over costs | 30 / 50 points (3 / 5 pips) / 60 s, early exit when momentum fades after 3 s |
| Hybrid adaptive | One strategy per setup from the regime. In priority order: excess spread or volatility means no trade, then liquidity sweep, breakout retest, strong trend (ADX 25+, aligned EMAs) for trend scalping, retracement (ADX 20-25) for pullback, sideways (ADX under 20) for Bollinger. Momentum when ticks show rapid movement | as the chosen strategy |

Choices the specification leaves open are fixed and documented at the top of `ea.hpp`. Each setup trades once; a stale setup expires.

### Risk and management

| Profile | Risk per trade | Daily loss | Drawdown from peak | Daily entries |
|---|---:|---:|---:|---:|
| Conservative (default) | 0.5% | 2% | 10% | 5 |
| Moderate | 1% | 3% | 15% | 10 |
| Aggressive demo | 2% | 5% | 20% | 15 |

- **Sizing:** the budget is equity times the risk %, capped by what's left of the day's loss budget and the drawdown budget. Size is that budget divided by the loss per 0.01 lot at the stop (plus a slippage allowance), **rounded down**.
- **Never forced:** if even 0.01 lot would risk too much, the trade is skipped and the minimum equity it would need is reported.
- **One position at a time**, with a **cooldown** after each exit and a **max spread** filter.
- **Daily loss and drawdown halts:** the EA stops and closes its trades. A daily-loss halt clears the next UTC day.
- **Break-even at 1R** (on by default) and an optional **ATR trailing stop**. In the simulator, break-even sits one point in profit, because a stop distance of 0 there means "no stop".
- **Its own trades only:** EA orders carry an `ea-` client ID or label, and the EA never touches your manual trades. Signing out or losing the connection stops it.
- **Kill switch** (□): stops the EA and closes its trades.

### Backtest

△ runs the current settings over M1 history: up to 5,000 bars (about 3.5 trading days) from the broker, or the simulator's last 511 bars.

- **Costs:** the current spread plus 2 points of slippage on entries and on stop or time exits.
- **Fills:** if a bar reaches both the stop and the target, the stop counts first. Break-even and trailing apply from the next bar.
- **Compounding:** equity compounds from your current balance under the chosen profile.
- **The report:** net and return, trades, win rate, profit factor, expectancy, maximum drawdown in money and percent, costs, longest losing streak, average hold, and the most common reason signals were skipped.
- **Verdict:** checked against the specification's gates (profit factor above 1.5, drawdown under 15%, positive expectancy, at least 30 trades). If no trade could be sized, it says how much equity would be needed.
- **Trend scalping needs about 3,000 M1 bars** to warm up its M15 EMA 200, so only the remaining ~2,000 bars of a 5,000-bar history produce its signals.
- **Adaptive momentum can't be backtested:** there's no tick history in the app, and the report says so instead of inventing results. Forward-test it on demo.

**The simulator is not a real test.** Its prices are a random walk; judge settings on broker history, then run on demo for days.

EA settings reset when the app restarts.

## Controls

- **Everywhere:** L/R or tap a tab to switch pages. Start opens the save-and-exit dialog.
- **Markets:** Up/Down picks an instrument, ✕ opens its chart, □ opens a new order, △ chooses which instruments are shown (six per page), Select pauses the simulator. The spread column is in points.
- **Chart:**
  - Left/Right pans and Up/Down zooms; you can also drag, or use the right stick.
  - ✕ cycles the period (M1 to monthly), □ the style, and △ the twelve indicators: SMA, Bollinger Bands, EMA, Parabolic SAR, RSI, MACD, ATR, Stochastic, CCI, Williams %R and Momentum.
  - On the practice chart, Select opens the drawing tools: level, vertical, trend, rectangle, Fibonacci and price alert.
- **Trade:**
  - Up/Down moves between fields and Left/Right changes them: order type, volume in lots, entry gap for pending orders, and stop loss and take profit in points.
  - □ cycles the trailing stop and △ cycles the pending-order expiry.
  - The last row asks for confirmation before anything is sent.
  - On OANDA, 0.01 lots is 1,000 units. Stop and target are sent as prices worked out from the current quote.
- **Positions:** ✕ manages a trade: change its stop loss and take profit, close part or all of it, or cancel a pending order. Reverse is practice-only. △ closes several at once.
- **History:** closed trades, with the **overall profit and loss** beside the title: every close since the practice account was last reset, or the broker's recent closed trades, plus how many and the win rate. In practice mode, △ opens the report and CSV export.
- **EA:** Up/Down picks a setting, Left/Right changes it, ✕ toggles break-even and trailing, △ backtests, ✕ on Start EA asks to confirm and starts it, □ is the kill switch.
- **Account:** broker status, and the practice accounts. Choose a **Starting balance** ($5 to $100,000) and **Leverage** (1:30 to 1:1000), then **Reset Practice N** to start that account over (it asks first). ✕ on Practice 1 or 2 switches account; □ toggles high contrast (blue rises, orange falls, hollow falling candles). △ opens the broker sign-in.

## Build

Vita (VitaSDK, with its libcurl, mbedTLS, OpenSSL, SDL2, SDL2_ttf, FreeType and HarfBuzz packages):

    cmake -S . -B build && cmake --build build      # build/VitaTrader4.vpk

Desktop preview (macOS or Linux; SDL2, SDL2_ttf, libcurl and OpenSSL). It runs the real UI, and can sign in to OANDA from the desktop:

    cmake -S . -B build-desktop -DVT_DESKTOP=ON && cmake --build build-desktop
    ASTRO_ASSETS=third_party/astro build-desktop/vt4
    # screenshots: ASTRO_SHOT=1 VT_PAGE=0..8 VT_SHOT=out.png build-desktop/vt4

Host tests run under AddressSanitizer and UBSan. They include:

- the JSON reader and the OANDA client and session, against a scripted fake server
- the UI driving OANDA flows (sign in, send an order, edit, close, read-only live)
- libcurl against a local fake OANDA server
- one verified-TLS request to api-fxpractice.oanda.com with a dummy token, which OANDA refuses with a 401
- the earlier simulator, vault and indicator suites

Run them with:

    ./verify.sh            # VT_OFFLINE=1 skips the internet check

## Files

- `VitaMT4Engine/json.*`: strict JSON reader
- `VitaMT4Engine/oanda.*`: OANDA v20 requests and responses; no I/O
- `VitaMT4Engine/https.*`: the libcurl transport
- `VitaMT4Engine/broker.*`: the broker session interface, and the OANDA session on its own thread
- `VitaMT4Engine/ctrader.*`: cTrader Open API JSON messages; no I/O
- `VitaMT4Engine/ctbroker.*`: the cTrader session, on its own thread
- `VitaMT4Engine/wsjson.*`: the WebSocket client for cTrader
- `ea.hpp`: the EZ Quantum Scalper strategies, tick buffer, risk sizing, backtester and runner; no I/O
- `credentials.hpp`: the sign-in form and vault actions
- `main.cpp`: the UI
- `third_party/astro`: the Astro UI kit. Its licences ship in the VPK under `assets/`.
- `assets/cacert.pem`: the Mozilla CA certificate list (MPL 2.0, via curl.se)

## Open work

- Run on a Vita:
  - start-up, rendering, the IME keyboard, touch
  - the network thread and TLS through mbedTLS, sleep and resume
  - a full order cycle on an IC Markets cTrader demo account
- Live (fxTrade) trading stays off until demo trading has been verified on hardware.
- No real broker sign-in has been tested: no cTrader or OANDA credentials were available while building. The cTrader session was tested against a scripted server and checked against the real demo host with fake credentials (it is refused, as it should be).
- The EA has not traded a real demo account yet, and no strategy has been evaluated on real broker history.
- IC Markets' Nasdaq is matched by the name USTEC (also NAS100 and US100); other cTrader brokers may name instruments differently.
- Saving EA settings; refreshing an expired cTrader token from the app.
- From the specification, not done: news and session filters (no economic calendar data in the app), tick-history backtests for Adaptive momentum, walk-forward optimisation, 150/500 ms delay scenarios, and partial closes.
- Streaming prices from OANDA (cTrader prices already stream).
