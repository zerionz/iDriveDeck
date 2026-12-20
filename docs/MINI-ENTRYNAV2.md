# MINI EntryNav2 local transports

ShiftDeck defaults to CDS-only in this fork: RPM and whole-km/h road speed come from engine.RPMSpeed and driving.speedActual. No gateway, laptop or diagnostic worker is required. Existing display settings are retained. To restore upstream diagnostic-first behavior, put A on one line in /var/local/data/EntryNavApps/shiftdeck-source and restart iDrive. Any other value selects CDS-only. This does not change the shared gateway used by other apps.

CDS values are change notifications; unchanged values remain valid until invalidation or subscription shutdown. Invalid and out-of-range samples remain blank. The diagnostic worker is not launched in CDS-only mode. On-car validation remains required after installing a new build.

## BoostDeck: read-only MOST worker

The MINI fork defaults to the isolated `boostdeck-most` worker; it runs only while the gauge page is visible. Put E on one line in `/var/local/data/EntryNavApps/boostdeck-source` to restore upstream Ethernet mode. The shared gateway file and BM3 are unchanged. The package retains the original Ethernet collector for rollback.

The worker sends only eight fixed DME measurement DIDs via the EntryNav2 06/F0 diagnostic tunnel. No session changes, writes, memory reads, DTC clear or ECU control services exist in this worker. EGS temperature stays unavailable. Existing decoders and freshness windows are retained. It closes its MOST connection after each scan, releases the iDriveDeck lease, and pauses when MINIStats reports a foreground/connected MOST session or its status cannot be read. Vendor calls have a six-second process watchdog; requests have bounded timeouts and late replies are discarded on teardown.

Firmware 202306092158 preflight resolved 99/101 strong plugin imports and matched all 34 PluginApp vtable slots. A parked RAM-only MOST probe read all seven DME gauge measurements plus ambient pressure on a MINI F57 JCW; samples included oil pressure 2.35 bar and coolant 94.65 C. This validates the isolated transport, not installed UI lifecycle or long-term stability. The B58-derived decoding still needs comparison against an independent logger before relying on values. No gear-temperature fallback or BM3 changes are included.

The original Python 3.9 host suite failed a TimeoutError/socket.timeout assumption; use current Python. On macOS the unrelated BM3 gateway-discovery test expects Linux's lo device; it remains outside this change. No test thresholds were relaxed. Do not operate diagnostics alongside ISTA, coding or flashing tools.
