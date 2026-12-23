#!/bin/sh
# Boot an image the way a PC boots a USB stick: UEFI firmware with blank NVRAM, no disk,
# the stick on an xHCI port, a USB keyboard. Serial console on stdio.
# usage: boot.sh stick.img [extra qemu args]     
# ARCH=arm boots the ARM build instead. NIC=e1000e for an Intel card, FW=OVMF_CODE_4M.secboot.strictnx.fd for hardened firmware
# SCREEN=password also serves the machine's display, and on a PC its speaker, to a browser on port 6080
img=$1; shift
display="-display none"
sound=""
if [ -n "$SCREEN" ]; then
  umask 077; printf %s "$SCREEN" > /tmp/vncpw
  display="-object secret,id=vncpw,file=/tmp/vncpw -vnc 127.0.0.1:0,password-secret=vncpw"
  mkdir -p /tmp/web; ln -sf /usr/share/novnc/* /tmp/web/; cp "$(dirname "$0")/screen.html" /tmp/web/
  printf 'vnc: 127.0.0.1:5900\nsnd: 127.0.0.1:5901\n' > /tmp/tokens
  if [ "$ARCH" != arm ]; then   # the PC speaker: raw samples through a pipe, to the page's sound button
    mkfifo /tmp/snd; python3 "$(dirname "$0")/sound.py" /tmp/snd 5901 &
    sound="-audiodev wav,id=snd0,path=/tmp/snd,out.frequency=22050,out.channels=1,out.format=s16,out.fixed-settings=on"
  fi
  websockify --web /tmp/web --token-plugin TokenFile --token-source /tmp/tokens 6080 >/dev/null 2>&1 &
fi
vars=$(mktemp); cp /usr/share/OVMF/OVMF_VARS_4M.fd "$vars"
if [ "$ARCH" = arm ]; then     # the same stick on a 64-bit ARM machine: BOOTAA64.EFI
  cp /usr/share/AAVMF/AAVMF_VARS.fd "$vars"
  exec qemu-system-aarch64 -machine virt -cpu max -m 512 -no-reboot $display \
    -drive if=pflash,format=raw,readonly=on,file=/usr/share/AAVMF/AAVMF_CODE.fd \
    -drive if=pflash,format=raw,file="$vars" \
    -device virtio-gpu-pci -device qemu-xhci -device usb-kbd \
    -drive if=none,id=stick,format=raw,file="$img" \
    -device usb-storage,id=plug,drive=stick,removable=on,bootindex=0 \
    -netdev "${NETDEV:-user,id=n}" -device virtio-net-pci,netdev=n -device virtio-rng-pci \
    -serial stdio -monitor none "$@"
fi
exec qemu-system-x86_64 -machine q35,smm=on${sound:+,pcspk-audiodev=snd0} $sound -cpu max -smp ${SMP:-4} -m 512 -no-reboot $display -vga std \
  -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/${FW:-OVMF_CODE_4M.fd} \
  -drive if=pflash,format=raw,file="$vars" \
  -device qemu-xhci -device usb-kbd \
  -drive if=none,id=stick,format=raw,file="$img" \
  -device usb-storage,id=plug,drive=stick,removable=on,bootindex=0 \
  -netdev "${NETDEV:-user,id=n}" -device "${NIC:-virtio-net-pci}",netdev=n \
  -serial stdio -monitor none "$@"
