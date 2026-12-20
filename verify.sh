#!/usr/bin/env bash
set -eu
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
for t in test controls regression studytest features credtest; do
 g++ -O1 -Wall -Wextra -Werror -std=c++17 -D_GLIBCXX_ASSERTIONS -DHOST_TEST -fsanitize=address,undefined -no-pie "$t.cpp" VitaMT4Engine/session.cpp VitaMT4Engine/vault.cpp -lcrypto -o "$work/$t"
 (cd "$work" && ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 "./$t")
 echo "$t PASS"
done
g++ -O1 -Wall -Wextra -Werror -std=c++17 -DHOST_TEST -fsanitize=address,undefined nettest.cpp VitaMT4Engine/net.cpp -o "$work/nettest"
"$work/nettest"
echo "net PASS"
g++ -O1 -Wall -Wextra -Werror -std=c++17 -DHOST_TEST -fsanitize=address,undefined vaulttest.cpp VitaMT4Engine/vault.cpp -lcrypto -o "$work/vaulttest"
(cd "$work" && ./vaulttest)
echo "vault and reconnect PASS"
g++ -std=c++17 -Wall -Wextra -Werror -pthread VitaMT4Engine/check.cpp VitaMT4Engine/session.cpp VitaMT4Engine/tls.cpp VitaMT4Engine/wss.cpp -lcurl -lssl -lcrypto -o "$work/check"
cp VitaMT4Engine/fixture.py "$work"
cd "$work"
for name in test other; do
 openssl req -x509 -newkey rsa:2048 -nodes -days 1 -subj /CN=fixture.invalid -addext "subjectAltName=DNS:fixture.invalid,IP:127.0.0.1" -out "$name.pem" -keyout "$name-key.pem" 2>/dev/null
done
mv test-key.pem key.pem
timeout 25 python fixture.py
echo "session, WSS and TLS PASS"
