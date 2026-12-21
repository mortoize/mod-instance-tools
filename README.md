<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/branding/logo-dark.png">
  <img src="docs/branding/logo-light.png" alt="Mortoize Instance Tools" width="720">
</picture>

# Instance Tools

**Personal instance lockout services and account/realm access.**

[![WotLK](https://img.shields.io/badge/WotLK-3.3.5a-d7b56d)](docs/README.md)
[![Release](https://img.shields.io/github/v/release/mortoize/mod-instance-tools?include_prereleases&label=release)](https://github.com/mortoize/mod-instance-tools/releases)
[![Issues](https://img.shields.io/github/issues/mortoize/mod-instance-tools)](https://github.com/mortoize/mod-instance-tools/issues)
[![Support](https://img.shields.io/badge/Buy_Me_a_Coffee-support-76b8e7)](https://buymeacoffee.com/mortoize)

[Documentation](docs/README.md) Â· [Releases](https://github.com/mortoize/mod-instance-tools/releases) Â· [Changelog](CHANGELOG.md) Â· [Support](SUPPORT.md)

</div>

## Features

- Paid personal lockout resets with account/realm access controls.
- Gold prices, UTC weekly allowances, durable receipts and safe transaction recovery.

## Quick start

Use the paired source set from **mortoize/wotlk-deployment**. Review the current guide and configuration before enabling the component.

[README_EN.md](README_EN.md) Â· [README_CS.md](README_CS.md)

The supported complete build targets Linux/amd64 and original WoW 3.3.5a. Module availability in the binary
and runtime enablement are separate; review each component's configuration and migration guide.

## Maintenance and validation

Independently maintained by **Mortoize**. [Maintenance policy](MAINTENANCE.md) defines own-base integration,
upstream tracking and the complete Deployment verification gate. Upstream PRs are forbidden.
Release status and acceptance limits are recorded with each version. The release badge reports GitHub metadata,
not an unexecuted CI or game-client test. [Contributing](CONTRIBUTING.md) explains the checks.

<details>
<summary>For developers</summary>

Native sources and existing tests remain in their component directories. Shared policy/artwork checks run with
`python3 scripts/check_repository.py`. Full companion compilation and Docker validation run through WotLK Deployment.
See [documentation](docs/README.md), [changelog](CHANGELOG.md) and [visual identity](docs/branding/README.md).

</details>

## Credits and support

Derived from [BeardBear33/mod-instance-tools](https://github.com/BeardBear33/mod-instance-tools); its authors and earlier project lineage retain their credits. See [credits](CREDITS.md) and the original licence files in this repository.
Report reproducible problems through [own Issues](https://github.com/mortoize/mod-instance-tools/issues); follow [security reporting](SECURITY.md) for sensitive data.
[Buy Me a Coffee](https://buymeacoffee.com/mortoize) supports development; donations are optional.
