# Security Policy

## Supported versions

Lumen Glass is pre-release software. Only the latest release (and `main`)
receives security fixes.

## Reporting a vulnerability

**Please do not report security problems in public issues.**

Use GitHub's private vulnerability reporting instead:

1. Go to the repository's **Security** tab.
2. Select **Report a vulnerability**.
3. Describe the problem, the affected version and the steps to reproduce.

You should receive a first response within 7 days. Once the problem is
confirmed, we will work on a fix and agree on a disclosure date with you. We are
happy to credit you in the release notes unless you prefer to stay anonymous.

## Scope

Examples of problems we consider security issues:

- Lumen Glass launching something other than what the user pinned.
- Configuration files or shortcuts that can make Lumen Glass run code with
  higher privileges than the current user.
- Memory-safety bugs that can be triggered by files Lumen Glass reads, such as
  wallpaper images, shortcuts or the configuration file.
