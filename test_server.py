import asyncio
import websockets

# 存储所有浏览器客户端
browser_clients = set()
esp32_client = None

async def handler(websocket):
    global esp32_client
    client_type = "unknown"

    try:
        first_msg = await websocket.recv()
        if isinstance(first_msg, bytes):
            client_type = "esp32"
            esp32_client = websocket
            print(f"ESP32 已连接！")

            # 把第一帧也转发给浏览器
            for ws in list(browser_clients):
                try:
                    await ws.send(first_msg)
                except:
                    browser_clients.discard(ws)

            frame_count = 1
            async for message in websocket:
                if isinstance(message, bytes):
                    frame_count += 1
                    size_kb = len(message) / 1024
                    print(f"收到第 {frame_count} 帧，大小: {size_kb:.1f} KB")
                    # 转发给所有浏览器（逐个发送，一个失败不影响其他）
                    for ws in list(browser_clients):
                        try:
                            await ws.send(message)
                        except:
                            browser_clients.discard(ws)
                else:
                    print(f"收到文本: {message}")
        else:
            # 浏览器发来文本 = 浏览器客户端
            client_type = "browser"
            browser_clients.add(websocket)
            print(f"浏览器已连接，当前 {len(browser_clients)} 个浏览器")
            await websocket.wait_closed()
    except websockets.exceptions.ConnectionClosed:
        print(f"{client_type} 连接异常断开")
    except Exception as e:
        print(f"{client_type} 错误: {e}")
    finally:
        if client_type == "esp32":
            esp32_client = None
            print("ESP32 断开连接")
        elif client_type == "browser":
            browser_clients.discard(websocket)
            print(f"浏览器断开，剩余 {len(browser_clients)} 个")

async def main():
    server = await websockets.serve(
        handler, "0.0.0.0", 8765,
        ping_interval=30,    # 30秒发一次 ping（与 ESP32 对齐）
        ping_timeout=30,     # pong 超时 30 秒
        max_size=10*1024*1024,  # 最大消息 10MB
    )
    print("WebSocket 测试服务已启动: ws://0.0.0.0:8765")
    await server.wait_closed()

asyncio.run(main())
