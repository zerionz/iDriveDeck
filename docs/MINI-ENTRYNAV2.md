# MINI EntryNav2 local transports

ShiftDeck defaults to CDS-only in this fork: RPM and whole-km/h road speed come from engine.RPMSpeed and driving.speedActual. No gateway, laptop or diagnostic worker is required. Existing display settings are retained. To restore upstream diagnostic-first behavior, put A on one line in /var/local/data/EntryNavApps/shiftdeck-source and restart iDrive. Any other value selects CDS-only. This does not change the shared gateway used by other apps.

CDS values are change notifications; unchanged values remain valid until invalidation or subscription shutdown. Invalid and out-of-range samples remain blank. The diagnostic worker is not launched in CDS-only mode. On-car validation remains required after installing a new build.
