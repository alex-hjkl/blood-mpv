# blood-mpv

Use the Blood version pinned in workspace.blood and libmpv client API 2.6+.
Run `just check`, `just test`, then `just ci` for release, fuzz, native integration
and external consumer checks. Run `just sanitize` after ownership or bridge edits.

- Keep the C ABI in src/native.blood and the symbol allowlist in package.blood
  synchronized. Pair every native allocation with cleanup on all error paths.
- Preserve player identity checks and borrowed event lifetimes. Avoid logging
  authenticated URLs. Test late events with a replaced or closed player.
- Keep public snippets compilable by tests/package.sh. For app changes run
  `just local test` in a sibling still-blood checkout.
- Use `just bump VERSION` for a reviewed version change. `just release-check`
  stays local. Only run `just release` when asked to push a tag for a CI draft.
