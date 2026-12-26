# Lethe — Modern C++23 / Qt 6 AmneziaWG Client

**Lethe** is a clean-room Linux desktop client, privileged tunnel daemon, and CLI for the **AmneziaWG** protocol (**v1.0, v1.5, v2.0, and v3.1**) and standard WireGuard, built in modern C++23 with Qt 6, LLVM Clang, mold, and xmake.

## Architecture

```
lethe/
├── common/     # Protocol model (AWG 1.0–3.1), .conf/UAPI/vpn:// codecs, libsodium crypto & AEAD vault, CIDR math, IPC, redacting logger
├── daemon/     # Privileged Linux service (lethed): amneziawg-go UAPI backend, simulation backend, rtnetlink routes, systemd-resolved D-Bus, atomic nftables firewall
├── client/     # Qt 6 Quick desktop application (lethe): Profile/Connection/Diagnostics managers, QR encode/decode, custom Swiss-precision QML UI
├── cli/        # Companion CLI utility (lethe-ctl) for headless scripting and validation
├── deploy/     # systemd unit, Polkit policy, XDG desktop launcher
└── tests/      # GoogleTest unit/IPC/QR suite + QtTest QML smoke verification
```

## Key Features

- **Full AmneziaWG 1.0 / 1.5 / 2.0 / 3.1 support**: `Jc`, `Jmin`, `Jmax`, `S1–S4`, scalar and range `H1–H4`, `I1–I5` CPS signatures, `HeaderProtectionKey`, `ContentPaddingAddition`, timing jitter ranges, `RandomTrailers`, `DisableCookies`, and range `PersistentKeepalive`.
- **Obfuscation Lab**: Live wire-packet size anatomy bar (`148+S1`, `92+S2`, `64+S3`, `32+S4` collision detection), curated DPI presets, CSPRNG collision-free parameter randomizer, and real-time CPS (`<b 0x...>`, `<c>`, `<t>`, `<r N>`, `<rc N>`, `<rd N>`) syntax & byte-count validator.
- **Import / Export & QR**: Native `.conf`, bidirectional Amnezia-compatible `vpn://` URIs (zlib + Base64URL + multi-part QR chunk framing), crisp QR export (`libqrencode`), and **QR decoding from screenshots or clipboard (`ZXing-C++`)**.
- **Encrypted Vault & Key Workbench**: Profiles encrypted at rest with `libsodium` **XChaCha20-Poly1305** (machine-bound or optional **Argon2id** master passphrase), portable encrypted backups (`.lthv`), RFC 7748 Curve25519 keypair generation & public key derivation with BLAKE2b fingerprints.
- **Linux Networking, Split Tunneling & Guard**: Clean `rtnetlink` policy routing (tables `200`/`51820` with `FRA_FWMASK` compatibility), **Exclude Listed** & **Include Only** app/CIDR/domain split tunneling with an active `/proc` Process Picker (`cgroup v2` + `nftables` `masquerade`, TCP MSS clamping, and DNS redirect), `systemd-resolved` D-Bus + `/etc/resolv.conf` fallback, and atomic `nftables` (`inet lethe_guard`) Kill Switch (standard + strict lockdown, LAN bypass, IPv6/DNS leak block).
- **Resilience, Ping & Localization**: Auto-reconnect with exponential backoff, profile failover, handshake staleness watchdog, live dual-trace RX/TX throughput oscilloscope, parallel ICMP/TCP endpoint ping with fastest-first sorting, external IP/DNS probe, System Doctor, built-in Simulation Backend, and live English / Russian (`ru`) localization.

## Build (xmake + LLVM Clang + mold)

Dependencies on Arch Linux:
`clang`, `mold`, `xmake`, `qt6-base`, `qt6-declarative`, `qt6-svg`, `libsodium`, `zlib`, `qrencode`, `zxing-cpp`, `gtest` (and `amneziawg-go` at runtime for live TUN tunnels).

```bash
# Configure maximum-optimization Release build (Clang + mold + -O3 + -march=native + ThinLTO + ICF)
xmake f -m release --toolchain=clang -y

# Build all binaries (lethe, lethed, lethe-ctl)
xmake build

# Build and run all unit, IPC, QR, and QML smoke tests
xmake build lethe_unit_tests lethe_qml_tests
xmake test -v
```

### Build Options

- `--native_arch=false` — disable `-march=native -mtune=native` for portable distribution binaries
- `--thin_lto=false` — disable LLVM ThinLTO
- `-m debug --sanitizers=true` — debug build with ASan + UBSan

## Running

```bash
# Desktop GUI (auto-connects to lethed or falls back to embedded local daemon for Simulation Mode)
./build/linux/x86_64/release/lethe

# Privileged system daemon (for real TUN tunnels, routing, DNS, nftables Kill Switch)
sudo ./build/linux/x86_64/release/lethed --socket /run/lethed/daemon.sock

# Companion CLI
./build/linux/x86_64/release/lethe-ctl keygen --awg31
./build/linux/x86_64/release/lethe-ctl validate my_tunnel.conf
./build/linux/x86_64/release/lethe-ctl doctor
```

## System Installation (Linux)

### Quick One-Line Install (`curl`)

Clones the repository into a temporary directory, compiles the release binaries, and installs `lethe`, `lethed`, `lethe-ctl`, systemd service, desktop entry, icon, and Polkit policy:

```bash
curl -fsSL https://raw.githubusercontent.com/p4nika19/lethe/main/install.sh | bash
```

You can also pass flags directly to update, check status, or uninstall:

```bash
# Update to latest main
curl -fsSL https://raw.githubusercontent.com/p4nika19/lethe/main/install.sh | bash -s -- --update

# Check installation status / uninstall
curl -fsSL https://raw.githubusercontent.com/p4nika19/lethe/main/install.sh | bash -s -- --status
curl -fsSL https://raw.githubusercontent.com/p4nika19/lethe/main/install.sh | bash -s -- --uninstall
```

### Local Interactive Installer

From an existing clone, run the interactive installer menu:

```bash
./install.sh
```

Non-interactive flags are also supported: `./install.sh --install | --update | --uninstall | --status`.

## License

Licensed under the [GNU General Public License v3.0](LICENSE).
