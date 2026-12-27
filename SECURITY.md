# Security

## Reporting a problem

Please don't open a public issue for a security problem. Use the repository host's private vulnerability reporting (on GitHub: the **Security** tab, **Report a vulnerability**). Include the spec or command that shows the problem, the release version or commit hash, `algodown targets` output, and your OS/architecture. You should typically hear back within a week but it's not a guarantee.

## What counts

- Generated code that does something the spec does not say (runs commands, reads or writes files, opens network connections) or that a malicious spec can use to escape what the spec appears to do.
- `algodown import` (or the planned `algodown env`) changing anything outside the paths it was given or the environments it created.
- Any network traffic from the compiler. Algodown never sends anything anywhere: no telemetry, no update checks.

## What Algodown does not promise

Generated programs run with the toolchains on your machine just like any other compiled or interpreted code: only build and execute specs or imported sources that you trust. Generated deployment files (such as Dockerfiles or Kubernetes manifests, when enabled) are starting points that you review before deploying.

See the [security model](docs/security-model.md) for what each command runs and how to list a spec's native code.
