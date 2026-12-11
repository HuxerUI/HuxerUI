# Security Policy

HuxerUI ships application-facing headers, the shared runtime, platform backends, the SDK, and build-time tooling. We take security reports across all of these components seriously and welcome good-faith research.

## Reporting a vulnerability

Submit suspected vulnerabilities through GitHub's private reporting form: [Report a vulnerability](https://github.com/HuxerUI/HuxerUI/security/advisories/new). Keep report details private until disclosure is coordinated with the maintainers.

Include the following in your report:

- Affected component and version (release tag, or commit and branch for `main`).
- Platform and configuration (Windows, macOS, Linux, Web, Android, or iOS; target architecture; and whether the SDK came from a release archive, source checkout, or `mcpp`).
- Description of the issue and the violated security property (confidentiality, integrity, availability, sandboxing, privilege boundary, or supply chain).
- Reproduction steps and a minimal proof of concept (files, crafted payloads, and commands).
- Reachable impact and attacker prerequisites.
- Whether the issue has been disclosed elsewhere and any planned publication date.
- Optional CWE identifier and CVSS assessment.

## What to expect

- We triage reports in the private advisory, request clarifications as needed, and share our assessment.
- Fixes are prioritized by severity and impact; timing depends on the issue and affected platforms.
- We coordinate disclosure with the reporter, publish a GitHub Security Advisory for confirmed vulnerabilities, and request a CVE through GitHub when appropriate.
- We credit reporters unless they ask to remain anonymous; note any preferred attribution in the report.

## Supported versions

| Version | Supported |
| --- | --- |
| Latest stable release | Yes |
| `main` | Yes |
| Older stable releases | No |
| Other branches and prereleases | Best effort |

Fixes may land on `main` and ship in a new release, with fixed versions listed in the advisory. Mention in the report if you cannot upgrade to a fixed version so we can discuss a workaround.

## Scope

In scope:

- Public headers under `include/huxerui/` and the shared runtime under `src/`.
- Platform backends under `platform/` (windowing, input, text, rendering, accessibility, files, HTTP, notifications, permissions, and system integration).
- The SDK CLI and project templates under `tools/huxerui_cli/`.
- Build-time tooling: `tools/resource_compiler` (`hrc`), `tools/codegen`, and generated resource handling.
- Installation and update paths: `install.sh`, `install.ps1`, the `huxerui` CLI updater, and generated packaging (including Windows installer helpers).
- Documented framework contracts: capability-style file grants, resource trust boundaries, HTTP transport behavior, platform payload serialization, and web or platform bridges.
- Supply-chain issues in release artifacts and dependency fetching used by the SDK and library helpers.

Out of scope unless the report demonstrates a framework defect:

- Vulnerabilities in application code built with HuxerUI or third-party libraries used by an application. Report those upstream, and notify us if the framework makes the issue unavoidable or silently unsafe.
- Vulnerabilities in `3dparty/` dependencies. Report them upstream first, and notify us if a HuxerUI API exposes users without a workaround.
- Vulnerabilities in operating-system, browser, GTK, UIKit, Android SDK, or toolchain components themselves.
- Findings that only show a missing hardening measure, documentation disagreement, or an unused code path without concrete impact.
- Denial of service requiring attacker control over the target application's configuration, build inputs, or user account, unless it crosses a documented trust boundary.
- Social engineering, phishing, physical access, or attacks requiring an already-compromised host.
- Automated scanner output without a human explanation of exploitable impact.

## Research guidelines

- Test only builds you own or applications you are authorized to test.
- Keep tests isolated from other users' data and services.
- Use the smallest demonstration needed to confirm the issue, then stop.
- Report privately and coordinate disclosure with the maintainers.

## Security-relevant contracts

Several subsystems document enforceable trust boundaries; bypassing one is typically a security bug rather than a feature request:

- [Files, URIs, and application storage](docs/design/files.md): capability-style file references, grant scoping, traversal constraints, deletion protection for application directories, and URI / local file URI parsing and conversion rules.
- [Resources](docs/design/resources.md): installed resource package trust model, package path rules, and compiled payload format.
- [HTTP Client](docs/design/http.md): request validation, streaming, cancellation, redirects, and platform transport responsibilities.
- [Web](docs/design/web.md): browser bridge boundaries, session identity, and host integration.
- [Permissions](docs/design/permissions.md): authorization states and platform settings behavior.
- [Platform support](docs/guide/platforms.md): supported hosts and backend capabilities.

Reports demonstrating a broken boundary are the most valuable; hardening suggestions for new or tighter boundaries are also welcome when labeled as such.

## Changes to this policy

This policy evolves with supported platforms, release processes, and disclosure commitments. The current version lives on the `main` branch.
