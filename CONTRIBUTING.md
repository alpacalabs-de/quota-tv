# Contributing

Thanks for helping! Bug reports, test reports (especially for the experimental Codex support, Linux and Windows) and pull requests are welcome.

## Licensing of contributions

QuotaTV is published under the [PolyForm Noncommercial License 1.0.0](LICENSE) and is also licensed commercially by Alpaca Labs (see [COMMERCIAL.md](COMMERCIAL.md)).

**By submitting a pull request, you agree that Alpaca Labs may use, modify and distribute your contribution under the PolyForm Noncommercial License and under commercial licenses, and that you have the right to grant this.** You keep the copyright of your contribution.

If you don't agree with this, please open an issue describing the change instead of a pull request.

## Practical notes

- Firmware: PlatformIO, `firmware/` – build with `pio run -e quotatv`; Arduino core 2.0.14 is required (see README).
- Companion: plain Python 3 without extra packages, `companion/quotatv_push.py`.
- Never commit secrets: `firmware/secrets.ini`, `companion/config.json` and `companion/state/` are git-ignored.
