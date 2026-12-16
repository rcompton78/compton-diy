# Workflow Config

## Repository

- **Git host:** github
- **Remote:** git@github.com:rcompton78/compton-diy.git
- **Base branch:** master
- **Branch prefix:** feature/
- **Tracker:** linear

## Package Manager

- **Package manager:** pnpm

## Linear

- **Team key:** COM
- **Team ID:** f1e10efe-5164-4d71-a8b2-b16d93f1447f
- **Default label:** compton-diy
- **Area mappings:**
  - cyd-clock: COM / Cyd Clock
  - tamagotchi-plus: COM / Tamagotchi+
  - basement-lights-dashboard: COM / Basement Lights
  - espframe: COM / EspFrame
  - media-room-dashboard: COM / Mediaroom Remote

## Commands

- **Lint:** `pnpm nx affected -t lint`
- **Build:** `pnpm nx affected -t build`
- **Test:** `pnpm nx affected -t test`

## Open Code Review Gate

- **Enabled:** no

## PR Checks

- **Wait limit:** 15
- **Expected checks:** build
- **Expected bots:** none
- **Timeout outcome:** ready-to-merge
