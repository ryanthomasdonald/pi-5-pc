#!/usr/bin/env python3
"""Boots the hub's SD card image in an emulator (QEMU), presses keys and takes pictures.

    hub/test/kernel.sh                        once: a kernel that knows the emulator
    hub/test/emulate.py OUTPUT "STEPS"        OUTPUT: a folder for pictures and logs

STEPS, separated by ";":
    wait S            seconds
    until TEXT        until the serial console says this (120 s at most)
    key K [N]         press a key (QEMU's names: up, down, ret, esc, y...), N times
    mouse DX DY       move the mouse, in its own steps
    click [right]     press its button and let it go
    hold, let go      ...or only one of them
    wheel N           above 0: up
    sh COMMAND        run it on the serial console, as root (development image)
    shot NAME         a picture of the screen: OUTPUT/NAME.ppm
    front NAME        a picture of the case's front screen: OUTPUT/NAME.pgm, and what the four
                      lights get (red, green, blue, unused; four times)
    power             a short press of the case's power button
    off               pull the power
    boot              and put it back: from the SD card
    boot ssd          the same without an SD card, from the SSD
    plug, unplug      the USB stick (--usb)

It is a Raspberry Pi 5's processor in a made-up computer: the system, the menu and the games
are the real ones, drawing through a real display driver, but it is much slower than a Pi,
and nothing here says anything about speed, the HDMI output or the case's hardware.
The case's front screen and lights are files here, which the real program writes as well.
Options: --image, --kernel, --size 1920x1080 (the screen), --card FILE (used again, and kept),
--set "NAME=value ..." (settings for the hub's programs, as in hub.env), --ssd FILE (an SSD:
made, 8 GB, if it isn't there), --usb FILE (a USB stick's contents, for "plug"), --net (a cable to
a pretend router, which gives it the address 10.0.2.15).
For Wi-Fi there is the kernel's pretend one: --set "HUB_WIFI_DRIVER=mac80211_hwsim". It has two
radios, wlan0 and wlan1: the hub uses the first; the other can be somebody's access point.
--fans: the case's fans, two-wire and PWM, and the cooler's, with the kernel's real drivers on
pretend pins. There is no thermometer: for one, HUB_SYS (common/sensors.h).
"""
import argparse, base64, gzip, os, pathlib, re, shutil, socket, struct, subprocess, sys, time

root = pathlib.Path(__file__).resolve().parents[2]
out_default = pathlib.Path(os.environ.get("HUB_OUTPUT", root / "output-hub"))
a = argparse.ArgumentParser()
a.add_argument("output", type=pathlib.Path)
a.add_argument("steps")
a.add_argument("--image", type=pathlib.Path, default=out_default / "images/sdcard.img")
a.add_argument("--kernel", type=pathlib.Path, default=out_default / "test-kernel/Image")
a.add_argument("--size", default="1920x1080")
a.add_argument("--card", type=pathlib.Path)
a.add_argument("--set", default="")
a.add_argument("--ssd", type=pathlib.Path)
a.add_argument("--usb", type=pathlib.Path)
a.add_argument("--net", action="store_true")
a.add_argument("--fans", action="store_true")
a = a.parse_args()
a.output.mkdir(parents=True, exist_ok=True)

card = a.card or a.output / "card.img"
if not (a.card and card.exists()):
    shutil.copyfile(a.image, card)
    os.truncate(card, 4 << 30)          # a 4 GB card
    # The serial console's login is on the Pi 5's port: put it on the emulator's. And the
    # lights' driver is a file here, which has to be there.
    with open(card, "rb") as f:
        second = struct.unpack("<I", f.read(512)[446 + 16 + 8:][:4])[0] * 512
    debugfs = [out_default / "host/sbin/debugfs", "-w", f"{card}?offset={second}"]
    table = subprocess.run([debugfs[0], "-R", "cat /etc/inittab", debugfs[2]], check=True,
                           capture_output=True, text=True).stdout
    (a.output / "inittab").write_text(table.replace("ttyAMA10", "ttyAMA0").replace(
        "\ntty1::", "\n::sysinit:/bin/touch /tmp/lights\ntty1::", 1))
    subprocess.run([*debugfs, "-f", "-"], check=True, capture_output=True, text=True,
                   input=f"rm /etc/inittab\nwrite {a.output}/inittab /etc/inittab\n")
if a.ssd and not a.ssd.exists():
    with open(a.ssd, "wb") as f:
        f.truncate(8 << 30)
width, height = a.size.split("x")


def start_from(disk):
    """What cmdline.txt on this disk's first partition says is the root filesystem: the Pi's
    firmware reads that too."""
    with open(disk, "rb") as f:
        first = struct.unpack("<I", f.read(512)[446 + 8:][:4])[0] * 512
    said = subprocess.run([out_default / "host/bin/mtype", "-i", f"{disk}@@{first}", "::/cmdline.txt"],
                          check=True, capture_output=True, text=True,
                          env={**os.environ, "MTOOLS_SKIP_CHECK": "1"}).stdout
    return re.search(r"root=\S+", said)[0]


COMPUTER = ["qemu-system-aarch64", "-cpu", "cortex-a76", "-smp", "4", "-m", "2G"]


def with_fans():
    """The made-up computer's device tree, with fans on its GPIO chip: named as on the Pi
    (board/hub-rear-fans-overlay.dts), but with their signal from software, and slow."""
    tree, dtc = a.output / "computer.dtb", out_default / "host/bin/dtc"
    subprocess.run([*COMPUTER, "-M", f"virt,dumpdtb={tree}"], check=True, capture_output=True)
    text = subprocess.run([dtc, "-I", "dtb", "-O", "dts", tree], check=True, capture_output=True, text=True).stdout
    gpio = re.search(r"pl061@[^{]*\{[^}]*phandle = <(\w+)>", text)[1]
    nodes = "".join(f"""
        hub_pwm{n}: hub_pwm{n} {{ compatible = "pwm-gpio"; #pwm-cells = <3>; gpios = <{gpio} {n} 0>; }};
        {name} {{ compatible = "pwm-fan"; pwms = <&hub_pwm{n} 0 20000000 0>; cooling-levels = <0 255>; #cooling-cells = <2>; }};
        """ for n, name in enumerate(("cooling_fan", "rear_fans"))) + f"""
        gpio_fan {{ compatible = "gpio-fan"; gpios = <{gpio} 2 0>; gpio-fan,speed-map = <0 0>, <5000 1>; }};
        """
    end = text.rindex("};")
    subprocess.run([dtc, "-I", "dts", "-O", "dtb", "-o", tree, "-"], input=text[:end] + nodes + text[end:],
                   check=True, capture_output=True, text=True)
    return ["-dtb", tree]


serial_log = open(a.output / "serial.txt", "wb")
fans = with_fans() if a.fans else []


class Machine:
    def __init__(self, ssd=False):
        self.said = b""
        self.seen = 0
        self.shell = False
        sockets = [a.output / "monitor", a.output / "serial"]
        for s in sockets:
            s.unlink(missing_ok=True)
        disks = [] if ssd else [
            "-drive", f"if=none,id=card,format=raw,file={card}",
            "-device", "sdhci-pci", "-device", "sd-card,drive=card"]
        if a.ssd:
            disks += ["-drive", f"if=none,id=ssd,format=raw,file={a.ssd}",
                      "-device", "nvme,serial=1,drive=ssd"]
        self.qemu = subprocess.Popen([
            *COMPUTER, "-M", "virt", *fans,
            "-kernel", a.kernel, "-append",
            f"{start_from(a.ssd if ssd else card)} rootwait ro console=ttyAMA0,115200 vt.global_cursor_default=0 "
            "consoleblank=0 loglevel=1 usbhid.mousepoll=1 usbhid.kbpoll=1 "
            # (init and all it starts get these as their environment)
            f"HUB_SCREEN_FILE=/tmp/front.pgm HUB_LEDS=/tmp/lights {a.set}",
            *disks,
            "-device", f"virtio-gpu-pci,xres={width},yres={height}", "-display", "none",
            "-device", "qemu-xhci", "-device", "usb-kbd", "-device", "usb-mouse",
            "-audiodev", f"wav,id=snd,path={a.output}/sound.wav", "-device", "usb-audio,audiodev=snd",
            # (an address that says it is a real card's: only those are called eth0)
            *(["-netdev", "user,id=net", "-device", "usb-net,netdev=net,mac=00:16:3e:12:34:56"] if a.net
              else ["-nic", "none"]), "-no-reboot",
            "-monitor", f"unix:{sockets[0]},server,nowait", "-serial", f"unix:{sockets[1]},server,nowait",
        ])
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

    def tell(self, command):            # the monitor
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

    def until(self, text, seconds=120):
        end = time.time() + seconds
        while time.time() < end and self.qemu.poll() is None:
            self.listen(0.2)
            at = self.said.find(text.encode(), self.seen)
            if at >= 0:
                self.seen = at + len(text)
                return True
        return False

    def run(self, command):             # in a root shell on the serial console
        if not self.shell:
            self.serial.sendall(b"\n")
            for ask, answer in ("login: ", b"root\n"), ("assword: ", b"hub\n"), ("# ", b"stty -echo\n"):
                self.until(ask, 30)
                self.serial.sendall(answer)
            self.until("# ", 10)
            self.shell = True
        serial_log.write(b"\n$ " + command.encode() + b"\n")
        start = self.seen
        self.serial.sendall(command.encode() + b"; echo END-$?-\n")
        self.until("END-", 60)
        said = self.said[start:self.seen - 4]
        self.until("# ", 10)
        return said.decode(errors="replace").replace("\r", "")


m, failed = Machine(), 0
for step in filter(None, (s.strip() for s in re.split(r";(?=\s*(?:wait|until|key|mouse|click|hold|let|wheel|sh|shot|front|power|off|boot|plug|unplug)\b|\s*$)", a.steps))):
    what, _, rest = step.partition(" ")
    if what == "wait":
        m.listen(float(rest))
    elif what == "until":
        if not m.until(rest):
            print(f"never said: {rest}")
            failed = 1
            break
    elif what == "key":
        name, _, times = rest.partition(" ")
        for _ in range(int(times or 1)):
            m.tell(f"sendkey {name} 80")
            m.listen(0.4)
    elif what == "mouse":               # (as a hand does it: a bit at a time)
        dx, dy = map(int, rest.split())
        n = max(1, (max(abs(dx), abs(dy)) + 39) // 40)
        for i in range(n):
            m.tell(f"mouse_move {dx * (i + 1) // n - dx * i // n} {dy * (i + 1) // n - dy * i // n}")
        m.listen(0.3)
    elif what == "click":
        m.tell(f"mouse_button {2 if rest == 'right' else 1}")
        m.listen(0.1)
        m.tell("mouse_button 0")
        m.listen(0.4)
    elif what in ("hold", "let"):
        m.tell(f"mouse_button {int(what == 'hold')}")
        m.listen(0.2)
    elif what == "wheel":
        for _ in range(abs(int(rest))):
            m.tell(f"mouse_move 0 0 {-1 if int(rest) > 0 else 1}")
        m.listen(0.3)
    elif what == "sh":
        print(f"$ {rest}\n{m.run(rest).strip()}")
    elif what == "shot":
        m.tell(f"screendump {a.output}/{rest}.ppm")
        m.listen(0.5)
    elif what == "front":
        said = m.run("gzip -c /tmp/front.pgm | base64; echo =====; od -An -tu1 -N16 /tmp/lights")
        picture, _, lights = said.partition("=====")
        try:
            (a.output / f"{rest}.pgm").write_bytes(gzip.decompress(base64.b64decode(picture)))
        except (ValueError, OSError) as e:
            print(f"front {rest}: no picture ({e})")
            failed = 1
        print(f"front {rest}: lights", " ".join(lights.split()))
    elif what == "power":
        m.tell("system_powerdown")
        m.listen(0.5)
    elif what == "off":
        m.qemu.kill()
        m.qemu.wait()
    elif what == "boot":
        m = Machine(ssd=rest == "ssd")
    elif what == "plug":
        m.tell(f"drive_add 0 if=none,id=stick,format=raw,file={a.usb}")
        m.tell("device_add usb-storage,id=stick,drive=stick,removable=on")
        m.listen(2)
    elif what == "unplug":
        m.tell("device_del stick")
        m.listen(2)
    else:
        sys.exit(f"what is \"{step}\"?")
m.listen(0.5)
print("the machine is", "on" if m.qemu.poll() is None else "off")
m.qemu.kill()
sys.exit(failed)
