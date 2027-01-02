#!/usr/bin/env python3
"""Boots the SD card image in an emulator (QEMU), uses it and takes pictures.

    test/kernel.sh                        once: a kernel that knows the emulator
    test/emulate.py OUTPUT "STEPS"        OUTPUT: a folder for pictures and logs

STEPS, separated by "/":
    wait S            seconds
    key K             press a key (QEMU's names: up, ret, esc, x...)
    pad STEPS         a 4dapter with an N64 controller is plugged in and used (fake4dapter.c)
    sh COMMAND        run it on the serial console, as root, and print what it says
    shot NAME         a picture of the screen: OUTPUT/NAME.ppm
    off, boot         pull the power; put it back

It is a Raspberry Pi 5's processor in a made-up computer: the system and the game are the real
ones, through a real display driver, real sound and real USB, but it is much slower than a Pi: nothing
here says anything about speed, HDMI or the real adapter.
"""
import argparse, os, pathlib, shutil, socket, struct, subprocess, sys, time

here = pathlib.Path(__file__).resolve().parent
out = pathlib.Path(os.environ.get("RM64_OUTPUT", here.parent / "output"))
a = argparse.ArgumentParser()
a.add_argument("output", type=pathlib.Path)
a.add_argument("steps")
a.add_argument("--size", default="1920x1200", help="the screen")
a.add_argument("--set", default="", help='"NAME=value ...": replaces lines of rm64.env')
a = a.parse_args()
a.output.mkdir(parents=True, exist_ok=True)

card = a.output / "card.img"
shutil.copyfile(out / "images/sdcard.img", card)
os.truncate(card, 1 << 30)              # (QEMU wants a power of two)
with open(card, "rb") as f:
    mbr = f.read(512)
first, second = (struct.unpack("<I", mbr[446 + 16 * i + 8:][:4])[0] * 512 for i in range(2))
env = {**os.environ, "MTOOLS_SKIP_CHECK": "1"}
tool = lambda name, *args, **k: subprocess.run([out / "host" / name, *args], check=True, capture_output=True, env=env, **k).stdout
fat = f"{card}@@{first}"

subprocess.run([next(out.glob("host/bin/aarch64-*linux-gcc")), "-static", "-O1", "-o", a.output / "fake4dapter",
                here / "fake4dapter.c"], check=True)
tool("bin/mcopy", "-o", "-i", fat, a.output / "fake4dapter", "::/fake4dapter")
settings = tool("bin/mtype", "-i", fat, "::/rm64.env", text=True)
(a.output / "rm64.env").write_text(settings + "\n" + a.set.replace(" ", "\n") + "\n")
tool("bin/mcopy", "-o", "-i", fat, a.output / "rm64.env", "::/rm64.env")
# the serial console's login is on the Pi 5's port: put it on the emulator's
ext = f"{card}?offset={second}"
table = tool("sbin/debugfs", "-R", "cat /etc/inittab", ext, text=True)
(a.output / "inittab").write_text(table.replace("ttyAMA10", "ttyAMA0"))
tool("sbin/debugfs", "-w", ext, "-f", "-", text=True, input=f"rm /etc/inittab\nwrite {a.output}/inittab /etc/inittab\n")
root = next(w for w in tool("bin/mtype", "-i", fat, "::/cmdline.txt", text=True).split() if w.startswith("root="))
width, height = a.size.split("x")
serial_log = open(a.output / "serial.txt", "wb")


class Machine:
    def __init__(self):
        self.said, self.seen, self.shell = b"", 0, False
        sockets = [a.output / "monitor", a.output / "serial"]
        for s in sockets:
            s.unlink(missing_ok=True)
        self.qemu = subprocess.Popen([
            "qemu-system-aarch64", "-M", "virt", "-cpu", "cortex-a76", "-smp", "4", "-m", "1G",
            "-kernel", out / "test-kernel/Image", "-append",
            f"{root} rootwait ro console=ttyAMA0,115200 vt.global_cursor_default=0 consoleblank=0 loglevel=1",
            "-drive", f"if=none,id=card,format=raw,file={card}", "-device", "sdhci-pci", "-device", "sd-card,drive=card",
            "-device", f"virtio-gpu-pci,xres={width},yres={height}", "-display", "none",
            "-device", "qemu-xhci", "-device", "usb-kbd", "-nic", "none", "-no-reboot",
            "-audiodev", f"wav,id=snd,path={a.output}/sound.wav", "-device", "usb-audio,audiodev=snd",
            "-monitor", f"unix:{sockets[0]},server,nowait", "-serial", f"unix:{sockets[1]},server,nowait"])
        self.monitor, self.serial = map(self.connect, sockets)
        self.serial.setblocking(False)

    def connect(self, path):
        for _ in range(100):
            try:
                s = socket.socket(socket.AF_UNIX)
                s.connect(str(path))
                return s
            except OSError:
                time.sleep(0.1)
        sys.exit("QEMU did not start")

    def tell(self, command):
        self.monitor.sendall(command.encode() + b"\n")
        time.sleep(0.05)

    def listen(self, seconds):
        end = time.time() + seconds
        while time.time() < end:
            try:
                data = self.serial.recv(65536)
                self.said += data
                serial_log.write(data)
                serial_log.flush()
            except BlockingIOError:
                time.sleep(0.05)

    def until(self, text, seconds):
        end = time.time() + seconds
        while time.time() < end and self.qemu.poll() is None:
            self.listen(0.1)
            at = self.said.find(text.encode(), self.seen)
            if at >= 0:
                self.seen = at + len(text)
                return True
        return False

    def run(self, command, seconds=120):
        if not self.shell:
            self.until("login: ", 90)
            for answer, ask in (b"root\n", "assword: "), (b"mario\n", "# "), (b"stty -echo\n", "# "):
                self.serial.sendall(answer)
                self.until(ask, 30)
            self.shell = True
        start = self.seen
        self.serial.sendall(command.encode() + b"; echo END-$?-\n")
        self.until("END-", seconds)
        said = self.said[start:self.seen - 4]
        self.until("# ", 10)
        return said.decode(errors="replace").replace("\r", "").strip()


m = Machine()
for step in filter(None, (s.strip() for s in a.steps.split(" / "))):
    what, _, rest = step.partition(" ")
    if what == "wait":
        m.listen(float(rest))
    elif what == "key":
        m.tell(f"sendkey {rest} 200")
        m.listen(0.4)
    elif what == "pad":
        said = m.run(f'modprobe uhid 2>/dev/null; /boot/fake4dapter "{rest}"')
        print("pad:", rest, said.replace("\n", " "))
    elif what == "sh":
        print(f"$ {rest}\n{m.run(rest)}")
    elif what == "shot":
        m.tell(f"screendump {a.output}/{rest}.ppm")
        m.listen(0.7)
    elif what == "off":
        m.qemu.kill()
        m.qemu.wait()
    elif what == "boot":
        m = Machine()
    else:
        sys.exit(f'what is "{step}"?')
print("the machine is", "on" if m.qemu.poll() is None else "off")
m.qemu.kill()
