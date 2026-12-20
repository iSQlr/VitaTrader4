#!/usr/bin/env python3
"""Local stand-in for the OANDA v20 REST API, for httpstest only.

Serves plain HTTP on 127.0.0.1 (the client refuses plain HTTP anywhere else).
Checks the bearer token and headers the way OANDA documents them, keeps one
account with trades in memory, and has a few failure switches:
  /v3/accounts/SLOW/...   sleeps past the client's timeout
  /v3/accounts/HUGE/...   sends a body over the client's size cap
Prints the port on the first line, then serves until killed.
"""
import json
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

TOKEN = "0123456789abcdef-0123456789abcdef"
ACCOUNT = "101-004-1234567-001"
state = {"next": 100, "trades": {}, "orders": {}, "posts": 0}


def price(v):
    return "%.5f" % v


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"  # keep-alive, as OANDA

    def log_message(self, *args):
        pass

    def reply(self, status, body):
        data = json.dumps(body).encode() if not isinstance(body, bytes) else body
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def body(self):
        n = int(self.headers.get("Content-Length") or 0)
        return json.loads(self.rfile.read(n) or b"{}")

    def auth(self):
        if self.headers.get("Authorization") != "Bearer " + TOKEN:
            self.reply(401, {"errorMessage": "Insufficient authorization to perform request."})
            return False
        if self.headers.get("Accept-Datetime-Format") != "UNIX":
            self.reply(400, {"errorMessage": "test server wants UNIX datetimes"})
            return False
        return True

    def route(self, method):
        if not self.auth():
            return
        path = self.path
        if "/SLOW/" in path:
            time.sleep(4)
            return self.reply(200, {})
        if "/HUGE/" in path:
            return self.reply(200, b'{"x":"' + b"a" * (5 << 20) + b'"}')
        if path == "/v3/accounts":
            return self.reply(200, {"accounts": [{"id": ACCOUNT, "tags": []}]})
        base = "/v3/accounts/" + ACCOUNT
        if not path.startswith(base):
            return self.reply(404, {"errorMessage": "The Account specified does not exist."})
        rest = path[len(base):]
        if rest == "/summary":
            return self.reply(200, {"account": {"id": ACCOUNT, "currency": "USD", "balance": "100000.00",
                                                "NAV": "100000.00", "unrealizedPL": "0.0", "marginUsed": "0.0",
                                                "marginAvailable": "100000.00", "openTradeCount": len(state["trades"]),
                                                "pendingOrderCount": 0}, "lastTransactionID": str(state["next"])})
        if rest.startswith("/pricing?instruments="):
            names = rest.split("=", 1)[1].replace("%2C", ",").split(",")
            return self.reply(200, {"prices": [{"type": "PRICE", "instrument": n, "tradeable": True,
                                                "time": "1700000000.000000000",
                                                "bids": [{"price": "1.10521", "liquidity": 1e6}],
                                                "asks": [{"price": "1.10535", "liquidity": 1e6}]} for n in names]})
        if rest == "/orders" and method == "POST":
            state["posts"] += 1
            o = self.body()["order"]
            state["next"] += 2
            tid = str(state["next"])
            cid = o.get("clientExtensions", {}).get("id", "")
            state["trades"][tid] = {"id": tid, "instrument": o["instrument"], "price": "1.10535",
                                    "openTime": "1700000000.0", "initialUnits": o["units"],
                                    "currentUnits": o["units"], "state": "OPEN", "realizedPL": "0.0",
                                    "unrealizedPL": "0.0"}
            state["orders"][cid] = {"id": str(state["next"] - 1), "state": "FILLED", "tradeOpenedID": tid}
            return self.reply(201, {"orderCreateTransaction": {"id": str(state["next"] - 1)},
                                    "orderFillTransaction": {"id": tid, "price": "1.10535",
                                                             "tradeOpened": {"tradeID": tid, "units": o["units"]}},
                                    "lastTransactionID": tid})
        if rest.startswith("/orders/@") and method == "GET":
            o = state["orders"].get(rest[len("/orders/@"):])
            return self.reply(200, {"order": o}) if o else self.reply(404, {"errorMessage": "Order not found"})
        if rest == "/openTrades":
            return self.reply(200, {"trades": list(state["trades"].values())})
        if rest.startswith("/trades/") and rest.endswith("/close") and method == "PUT":
            tid = rest.split("/")[2]
            if self.body().get("units") != "ALL" or tid not in state["trades"]:
                return self.reply(404, {"errorMessage": "trade not found"})
            del state["trades"][tid]
            return self.reply(200, {"orderFillTransaction": {"id": "x"}})
        if rest == "/stats":
            return self.reply(200, {"posts": state["posts"]})
        return self.reply(404, {"errorMessage": "no route " + rest})

    def do_GET(self):
        self.route("GET")

    def do_POST(self):
        self.route("POST")

    def do_PUT(self):
        self.route("PUT")


class Server(ThreadingHTTPServer):
    daemon_threads = True

    def handle_error(self, request, client_address):
        pass  # the client hanging up on SLOW is expected


if __name__ == "__main__":
    server = Server(("127.0.0.1", 0), Handler)
    print(server.server_address[1], flush=True)
    server.serve_forever()
