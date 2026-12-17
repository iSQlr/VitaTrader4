"""Run the host channel checks on loopback with an ephemeral test CA."""
import asyncio
import ssl
import websockets

async def respond(ws):
    try:
        assert await ws.recv() == b'fixture'
        await ws.send([b'x'*9000,b'y'*20])
        await ws.send(b'z'*262145)
        await ws.wait_closed()
    except websockets.ConnectionClosed:
        pass

async def main():
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain('test.pem', 'key.pem')
    async with websockets.serve(respond, '127.0.0.1', 0, ssl=ctx, compression=None, close_timeout=1) as listener:
        port = listener.sockets[0].getsockname()[1]
        child = await asyncio.create_subprocess_exec('./check', str(port))
        if await child.wait():
            raise SystemExit(1)

asyncio.run(main())
