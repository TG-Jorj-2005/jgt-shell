# Task 2 P1 API notes

- `jgt_core` provides `Result<T>`, stable generated error IDs and lookup, monotonic
  deadlines, loop and descriptor-watch contracts, RAII subscriptions, and typed
  observable revisions for loop-owned state.
- `jgt_diagnostics` provides structured logs with typed fields, per-module verbosity,
  a bounded ring, per-module and code rate limiting, optional journald output,
  home-path abbreviation, and an observable module health registry.
- `jgt_platform_api` provides typed compositor snapshots and actions, including
  generation-aware workspace and window IDs.
- `jgt_platform_os` provides RAII file descriptors, an epoll loop with cross-thread
  posting and timers, plus lazy bounded workers with cancellation, deadlines,
  coalescing, and a shared byte budget.
- `XdgPaths` resolves config, state, cache, and runtime directories. Runtime
  requires an existing private root and a private application directory.
- `atomicWrite` writes private files with file and directory sync. `FileLock`
  serializes cooperating writers. `writeIfBaseHashMatches` compares a SHA-256
  digest under the lock and treats an empty expected revision as a missing file.
  `readFileBounded` caps bytes read. `rotateBackups` takes the previous contents
  after commit and retains five snapshots in the caller's private backup directory.
- SHA-256 and temporary filename randomness use the existing OpenSSL Crypto link.

## Known gaps

- P2 owns config validation, last-known-good promotion, and backup orchestration.
- An interrupted backup prune can leave extra snapshots until the next rotation.
  External writers that ignore the advisory lock can race a config commit.
- Unit tests cover a failed rename. Fault injection for file and directory sync
  failures and integration with desktop services remain open.
- LeakSanitizer cannot inspect threads in the restricted runner. ASan and UBSan
  can run there with `ASAN_OPTIONS=detect_leaks=0`.
