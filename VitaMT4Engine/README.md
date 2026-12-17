# VitaMT4Engine • pre-integration build

This is an ARM library for session bookkeeping, TLS and binary WebSockets. No MT4 wire protocol is implemented. The practice UI links the complete library but only uses the availability message. The simulator never supplies data to a broker account.

## Boundaries

- Channel uses libcurl directly. It opens a wss URL with certificate and hostname checks and no proxy, redirects or automatic retries. Initialise the Vita network stack and curl_global_init before using a worker, and provide a trusted CA file. The endpoint must come from trusted provider configuration. Receive returns Waiting until a whole binary message arrives. The message limit is 256 KiB. A failed write must be reconciled before retrying. This layer has no MT4 encoding or broker endpoint. Test credentials are never needed.

- Profile is an exact server, login ID and single symbol supplied by a future provider. No server directory or network address is inferred from the label.
- Tls wraps an already connected blocking socket. Supply a trusted local CA bundle, DNS hostname, correct clock and socket timeouts. The caller owns the socket. Partial writes must be handled. Certificate validation errors close the TLS state. Device entropy, socket compatibility and CA provisioning have not been verified. Do not deploy the development OpenSSL build with financial credentials.
- Session is single-threaded. Only a provider that has authenticated the actual account may call authenticated(). It invalidates the prior generation. It does not perform login. Sync requires matching identity. Quotes carry monotonic local receipt time in milliseconds, per-session sequence and integer price ticks. History requires ascending UTC timestamps and valid candle ranges.
- Reserve records a local request only. It does not send instructions or implement broker limits. After any ambiguous response, block further requests. Reconcile requires an independently verified final outcome, a correlated ID and an authoritative snapshot. The library cannot establish those facts itself. No automatic resend. Protection is in-memory only. Add durable journaling before broker integration.
- Net (net.hpp) loads the NET sysmodule, starts SceNet with a 1 MiB static pool (or reuses an existing stack), starts SceNetCtl and calls curl_global_init, unwinding in reverse on failure or exit. It reports Wi-Fi state and the IP address; the app shows these on the Accounts tab. Order and unwinding are covered by nettest.cpp on the host. Not yet verified on hardware.
- Vault (vault.hpp) seals a server label, login and password with AES-256-GCM under a key from PBKDF2-HMAC-SHA256 (120,000 iterations by default, stored per file) of the user's passphrase (at least 6 characters). The console's OpenPSID is bound in as authenticated data, so a copied file does not open on another Vita. Salt and nonce come from sceKernelGetRandomNumber. Files are written via a temporary file and overwritten before removal. Throttle delays unlock attempts after 3 failures, in memory only. A short numeric PIN can still be brute-forced offline by anyone holding the file and the console ID, so recommend a long passphrase. Unlock time on hardware has not been measured; tune the iteration count on a device to about one second.
- Reconnect (reconnect.hpp) schedules connection attempts with jittered exponential backoff (1 s to 60 s), waits while Wi-Fi is down, resets after 30 s of stable connection and stops after an authentication rejection. It never resends requests; outstanding orders still go through Session::reconcile.
- Neither is wired into the UI yet. There is no broker login for them to serve, and the app should not ask for credentials until there is.
- Missing components include server discovery, MT4 message definitions and authentication, event subscriptions, broker-side order management, credential entry UI, demo verification and hardware testing. No live mode exists.

## Compatibility questions for the SDK vendor

Can you supply a portable C or C++ source licence for the MT4 Web client or a static build for ARMv7-A VitaSDK arm-vita-eabi without Windows or Linux runtime dependencies? Does it connect without third-party relays, and how can we check support for a specific Exness server label without providing credentials? Which demo environments and order reconciliation identifiers are available?

## References

- https://get.exness.help/hc/en-us/articles/27866287512476-Exness-API
- https://www.metatrader4.com/en/brokers/api
- https://www.mtsocketapi.com/mtsocketapi-sdk.html
