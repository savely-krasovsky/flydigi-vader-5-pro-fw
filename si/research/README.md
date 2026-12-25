# SI research inputs

Keep experiments out of the firmware source list. Many files implement
alternatives or only the paths exercised by one fixture. For example the
common dispatcher in `maintainable/board_dispatch_select_native.c` hands
each handler a whole packet to check again. The factory code validates
once. The handler for group 3 of command 20 is missing from that experiment.

The original [PASS262 report](PASS262.md) and scripts use private inputs.
To replay them unchanged, ask the author for the following, subject to
permission to share. Short hashes identify the manifests in
[evidence-pass262-summary.json](evidence-pass262-summary.json) and
[evidence-direct-pass262.json](evidence-direct-pass262.json).

* `si-static-audit/matching-dot/native-pass66/batch66.py`, `pi32.py`,
  `differential_service.py` and the modules and metadata they import, including
  the function boundaries, RAM copy map and oracle setup.
* The PASS262 direct ledger (`fbef08f9`), the omitted source bindings and
  sources, symbol and relocation maps, linker and checks. The mixed manifest
  (`528f404c`) identifies the provenance of 1,859 providers. Replaying that
  proof would still leave the C reconstruction to do.
* The PASS246 execution manifest (`50c9a145`) and source for
  `typed-irq-model/irq_native.o`, `typed-rtos-pool/pool.o`,
  `typed-controller-pass218/ring20_extended_native.o` and
  `typed-controller-pass219/sha_full_native.o`. The read handler
  `typed-controller-pass203/le_read_native.c` needs an interface for the
  omitted packet templates.
* The SDK revision and configuration, library digests, memory layout and
  symbols. A device dump, private keys and redistributions of closed
  libraries are unnecessary.

The stock application is an independent test input. Neither a compiler nor
a firmware linker should consult it to fill a gap. Keep reference files,
maps generated from them and transient objects under ignored directories.
