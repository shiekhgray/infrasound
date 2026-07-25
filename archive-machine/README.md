# Archive machine — monitoring stack

PRD Part 3. This is the big Linux box with the real disks: the permanent home for
both the miniSEED archive and the monitoring stack.

Three containers:

| Container | Purpose |
|---|---|
| `infrasound-prometheus` | Scrapes the Le Potato's exporter. Long retention. |
| `infrasound-grafana` | Time series + heatmap panels, provisioned from disk. |
| `infrasound-node-exporter` | Archive disk space. Not in the PRD — see below. |

`node-exporter` is the one addition beyond what the PRD specifies. The archive is
never pruned and is the system of record, so a disk that silently fills is the
failure mode that actually loses data. It feeds the two `archive-storage` alerts.

## Quick start

```bash
cp .env.example .env          # then edit: at minimum set GRAFANA_ADMIN_PASSWORD
$EDITOR prometheus/targets/lepotato.json   # set the Le Potato's real address
docker compose up -d
```

Grafana: http://127.0.0.1:3000 · Prometheus: http://127.0.0.1:9090

Grafana takes 30–60s on first start to run its SQLite migrations. It reports
`running` well before it answers HTTP; wait on `/api/health`, not on container state.

## Layout on disk

Data lives on `/backup` (3.6T md1 RAID), **not** under this directory. `/` and
`/home` on this machine are both ~86–89% full and are not viable for a
multi-year archive.

```
/backup/gray/infrasound/
├── archive/          # rsync destination, SDS tree — the system of record
│   └── XX/GARGE/{HHZ.D,HNZ.D}/
├── prometheus/       # TSDB
└── grafana/          # Grafana SQLite DB + state
```

Change `INFRASOUND_DATA_ROOT` in `.env` to relocate all three.

## Pointing Prometheus at the Le Potato

Prometheus does **not** expand environment variables in its config file, so the
target address is not in `.env`. It lives in `prometheus/targets/lepotato.json`,
loaded via `file_sd_configs`. Edit that file and Prometheus picks it up within
~30s — no restart, no reload needed.

Until the Le Potato exists, that target shows as `DOWN` with a DNS failure. That
is expected and is not a broken stack.

## Metric names this stack expects

The dashboards and alerts are written against these names. The Le Potato exporter
(PRD Part 2, item 9) has to match them, or panels render empty:

| Metric | Labels | Notes |
|---|---|---|
| `infrasound_psd_amplitude` | `channel`, `freq_hz` | One series per integer Hz bin, 2–40. Drives the heatmap. |
| `infrasound_band_rms` | `channel`, `band` | Band values as `2-5`, `5-10`, `10-20`, `20-40`. |

`channel` is `geophone` or `accelerometer`. `band` naming is a choice made here,
not in the PRD — if the exporter ends up using different band label values, fix
them in `grafana/dashboards/infrasound-overview.json`.

## Scrape interval vs. the 10s PSD window

The PRD flags this as an open question. Current setting is a **15s scrape against
the 10s PSD window**, chosen deliberately: 15s is not a divisor of 10s, so scrapes
drift across the exporter's update boundary rather than aliasing onto it. A torn
read then corrupts at most one sample instead of every sample.

The better fix is on the exporter side — double-buffer the gauge set and swap
atomically after each Welch computation. If that gets built, drop this to a 10s
scrape and get one sample per PSD window with no aliasing concern at all.

## Dashboards are code

`allowUiUpdates: false`. Editing a panel in the browser works for experimenting,
but the file on disk is re-applied every 30s and will overwrite it. To keep a
change: dashboard settings → JSON Model → copy back into
`grafana/dashboards/infrasound-overview.json`.

## Alerts

Rules are in `prometheus/alerts.yml`, evaluated by Prometheus. There is **no
Alertmanager and no notification routing** — alerts fire and are visible at
http://127.0.0.1:9090/alerts, but nothing emails or pages you. Add Alertmanager
if you want to actually be told.

The Le Potato alerts are tiered against the local buffer: 15m is a warning
(local buffering covers it), 24h is critical (still inside the 14-day window,
but the archive has received nothing for a day).

## Network exposure

**Grafana is reachable from the LAN** at http://192.168.10.211:3000. Prometheus
stays loopback-only.

Bind addresses are `GRAFANA_BIND` / `PROMETHEUS_BIND` in `.env` — flip either to
`0.0.0.0` or `127.0.0.1` and `docker compose up -d` to change it.

Prometheus is deliberately not exposed: it has no authentication of any kind, and
`--web.enable-lifecycle` gives it a `POST /-/reload` endpoint. Nothing on the
dashboards needs it reachable, since Grafana proxies every query server-side. To
get at the raw Prometheus UI (targets, alerts, PromQL) from another machine:

```bash
ssh -L 9090:127.0.0.1:9090 gray@192.168.10.211
# then browse to http://localhost:9090
```

Two notes on the firewall. The `FedoraWorkstation` zone already permits
`1025-65535/tcp`, so nothing needed opening. And Docker's published ports bypass
firewalld's filter rules anyway — it inserts DNAT rules in the nat table — so
do not rely on firewalld to keep a published container port private. The bind
address is what actually controls exposure.

> The Grafana admin password is `changeme`. That is a deliberate choice for a
> trusted home LAN, but it does mean anyone on `192.168.10.0/24` who reaches
> port 3000 gets admin. Change `GRAFANA_ADMIN_PASSWORD` in `.env` and restart
> if this box ever lands on a less trusted network, or if the LAN gains guest
> devices.

## Not done here

- **SSH keys / rsync from the Le Potato.** The destination directory exists and
  is ready to receive, but key exchange is a manual step (PRD open questions).
- **ObsPy analysis environment.** PRD Part 3 item 3 mentions deeper spectral
  analysis reading the SDS tree directly via `obspy.clients.filesystem.sds`.
  That is a separate Python environment, not part of this container stack.
