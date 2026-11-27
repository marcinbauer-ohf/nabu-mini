"""Check the Swift Noise client against the reference `noise` library: a fake ESPHome device that does the
handshake, expects Hello, then starts a voice run and checks the bridge answers with VoiceAssistantResponse.
Run: python test_fake_device.py (needs `pip install noiseprotocol`), then the mac binary with DEVICE=127.0.0.1."""
import base64, os, socket, sys
from noise.connection import NoiseConnection

KEY = base64.b64encode(bytes(range(32))).decode()
print("KEY=" + KEY, flush=True)

def read_frame(s):
    head = s.recv(3, socket.MSG_WAITALL)
    assert head[0] == 1, head
    return s.recv((head[1] << 8) | head[2], socket.MSG_WAITALL)

def send_frame(s, data):
    s.sendall(bytes((1, len(data) >> 8, len(data) & 0xFF)) + data)

srv = socket.create_server(("127.0.0.1", 6053))
s, _ = srv.accept()
p = NoiseConnection.from_name(b"Noise_NNpsk0_25519_ChaChaPoly_SHA256")
p.set_as_responder()
p.set_psks(base64.b64decode(KEY))
p.set_prologue(b"NoiseAPIInit\x00\x00")
p.start_handshake()

assert read_frame(s) == b""  # client hello
hs = read_frame(s)
assert hs[0] == 0
p.read_message(hs[1:])
send_frame(s, b"\x01fake-device\x00aa:bb\x00")
send_frame(s, b"\x00" + p.write_message())

def read_msg():
    m = p.decrypt(read_frame(s))
    return (m[0] << 8) | m[1], m[4:4 + ((m[2] << 8) | m[3])]

def send_msg(t, payload=b""):
    send_frame(s, p.encrypt(bytes((t >> 8, t & 0xFF, len(payload) >> 8, len(payload) & 0xFF)) + payload))

t, hello = read_msg()
assert t == 1 and b"Fake HA" in hello, (t, hello)
seen = {read_msg()[0], read_msg()[0], read_msg()[0]}
assert seen == {11, 20, 89}, seen
send_msg(7)  # ping
assert read_msg()[0] == 8
send_msg(90, b"\x08\x01")  # VoiceAssistantRequest start=true
assert read_msg()[0] == 91
print("OK: handshake, hello, subscriptions, ping and voice start all work", flush=True)
os._exit(0)
