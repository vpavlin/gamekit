# gk-relay

A gaming relay for gamekit's real-time games: it lists open matches, introduces players so they can
connect directly, and carries their packets when they can't. It can't read them. How it works:
[docs/realtime.md](../docs/realtime.md).

```sh
nix run "github:vpavlin/gamekit?dir=relay" -- --name "my relay"
```

It needs one **UDP port the internet can reach** (47700): open it in the firewall. It announces itself
through Logos service discovery once another relay has confirmed that it can be reached. If no other relay
is around to ask, say where it is: `--public your.host.name`.

`gk-relay --find` lists the relays there are. `gk-relay --help` has the limits and allowlists.

**As a container:** `nix build "github:vpavlin/gamekit?dir=relay#image" && docker load < result`, then
`docker run -d --restart unless-stopped --network host gk-relay:0.1.0 --name "my relay" --public your.host.name`

**With systemd** (`/etc/systemd/system/gk-relay.service`):

```ini
[Unit]
Description=gamekit gaming relay
After=network-online.target
Wants=network-online.target

[Service]
ExecStart=/usr/local/bin/gk-relay --name "my relay" --public your.host.name
DynamicUser=yes
Restart=always
NoNewPrivileges=yes
ProtectSystem=strict
ProtectHome=yes

[Install]
WantedBy=multi-user.target
```

**What it costs:** about 120 kbit/s down and 40 up per player it carries (Ohmageddon with a full arena of eight), and
next to nothing for players who connect directly. `--mbit` caps the total.
