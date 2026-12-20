#!/usr/bin/env bash
# Host tests. Needs a C++17 compiler, OpenSSL (libcrypto), libcurl and python3.
#   ./verify.sh              everything, including one TLS request to
#                            api-fxpractice.oanda.com with a dummy token
#   VT_OFFLINE=1 ./verify.sh no internet use
set -eu
root=$(cd "$(dirname "$0")" && pwd)
cd "$root"
work=$(mktemp -d)
server=""
trap 'st=$?; [ -n "$server" ] && kill "$server" 2>/dev/null; rm -rf "$work"; exit $st' EXIT

ssl=$(brew --prefix openssl 2>/dev/null || true)
inc=() lib=()
if [ -n "$ssl" ] && [ -d "$ssl/include" ]; then inc=(-I"$ssl/include"); lib=(-L"$ssl/lib"); fi
san=(-fsanitize=address,undefined -fno-sanitize-recover=all)
cxx=(c++ -O1 -g -std=c++17 -Wall -Wextra -Werror -Wno-missing-field-initializers
     -D_GLIBCXX_ASSERTIONS -DHOST_TEST "${san[@]}")
A=third_party/astro
export ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 ASTRO_ASSETS="$root/$A"

# Astro, minus its SDL backend and app shell, over a headless drawing layer.
mkdir "$work/astro"
for f in $A/src/as_core.c $A/src/as_theme.c $A/src/as_palette.c $A/src/as_input.c \
         $A/src/as_touch.c $A/src/as_icons.c $A/src/ui/*.c tools/as_gfx_null.c; do
  cc -std=gnu11 -O1 -g -w "${san[@]}" -I$A/include -I$A/include/astro -I$A/third_party \
     -I$A/third_party/stb -I$A/src -c "$f" -o "$work/astro/$(basename "$f" .c).o"
done
ar rcs "$work/libastro_null.a" "$work"/astro/*.o

engine=(VitaMT4Engine/session.cpp VitaMT4Engine/vault.cpp VitaMT4Engine/broker.cpp
        VitaMT4Engine/oanda.cpp VitaMT4Engine/json.cpp VitaMT4Engine/https.cpp VitaMT4Engine/net.cpp
        VitaMT4Engine/ctbroker.cpp VitaMT4Engine/ctrader.cpp VitaMT4Engine/wsjson.cpp)
build() { # name sources...
  local name=$1; shift
  "${cxx[@]}" -I$A/include ${inc[@]+"${inc[@]}"} "$@" -L"$work" -lastro_null ${lib[@]+"${lib[@]}"} -lcrypto -lcurl -o "$work/$name"
}
for t in test controls regression studytest features credtest uitest eatest; do
  build "$t" "$t.cpp" "${engine[@]}"
  (cd "$work" && "./$t")
  echo "$t PASS"
done
build nettest nettest.cpp VitaMT4Engine/net.cpp
"$work/nettest"
echo "net PASS"
build vaulttest vaulttest.cpp VitaMT4Engine/vault.cpp
(cd "$work" && ./vaulttest)
echo "vault and reconnect PASS"
build oandatest oandatest.cpp "${engine[@]}"
"$work/oandatest"
build ctradertest ctradertest.cpp "${engine[@]}"
"$work/ctradertest"

# libcurl against the local fake OANDA, then TLS against the real host.
curlinc=() curllib=() wrong=()
curlp=$(brew --prefix curl 2>/dev/null || true)
if [ -n "$curlp" ] && [ -d "$curlp/lib" ]; then
  # Homebrew's libcurl trusts only the CA file it is given, like the Vita's.
  curlinc=(-I"$curlp/include"); curllib=(-L"$curlp/lib" -Wl,-rpath,"$curlp/lib")
  openssl req -x509 -newkey rsa:2048 -nodes -days 1 -subj "/CN=Not A Real Root" \
    -keyout "$work/wrong.key" -out "$work/wrong-ca.pem" 2>/dev/null
  wrong=("$work/wrong-ca.pem")
fi
"${cxx[@]}" ${curlinc[@]+"${curlinc[@]}"} ${inc[@]+"${inc[@]}"} httpstest.cpp VitaMT4Engine/https.cpp VitaMT4Engine/oanda.cpp \
  VitaMT4Engine/json.cpp VitaMT4Engine/vault.cpp VitaMT4Engine/ctbroker.cpp VitaMT4Engine/ctrader.cpp VitaMT4Engine/wsjson.cpp ${curllib[@]+"${curllib[@]}"} ${lib[@]+"${lib[@]}"} -lcurl -lcrypto -o "$work/httpstest"
python3 tools/fake_oanda.py > "$work/port" &
server=$!
disown "$server" 2>/dev/null || true
for _ in 1 2 3 4 5 6 7 8 9 10; do [ -s "$work/port" ] && break; sleep 0.2; done
"$work/httpstest" "$(head -1 "$work/port")" assets/cacert.pem ${wrong[@]+"${wrong[@]}"}
[ -z "${wrong[*]+x}" ] || [ ${#wrong[@]} -eq 0 ] && echo "(wrong-CA check skipped: needs Homebrew curl; Apple's libcurl also trusts the keychain)"

# The 0.3 WebSocket session layer, when its fixture's tools are present.
if python3 -c "import websockets" 2>/dev/null && command -v timeout >/dev/null; then
  g++ -std=c++17 -Wall -Wextra -Werror -pthread ${inc[@]+"${inc[@]}"} VitaMT4Engine/check.cpp VitaMT4Engine/session.cpp \
    VitaMT4Engine/tls.cpp VitaMT4Engine/wss.cpp ${lib[@]+"${lib[@]}"} -lcurl -lssl -lcrypto -o "$work/check"
  cp VitaMT4Engine/fixture.py "$work"
  (cd "$work"
   for name in test other; do
     openssl req -x509 -newkey rsa:2048 -nodes -days 1 -subj /CN=fixture.invalid \
       -addext "subjectAltName=DNS:fixture.invalid,IP:127.0.0.1" -out "$name.pem" -keyout "$name-key.pem" 2>/dev/null
   done
   mv test-key.pem key.pem
   timeout 25 python3 fixture.py)
  echo "session, WSS and TLS PASS"
else
  echo "(WSS fixture skipped: needs python3 websockets and timeout)"
fi
echo "ALL PASS"
