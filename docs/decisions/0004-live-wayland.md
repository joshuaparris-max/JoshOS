# ADR 0004 — adopt Stage 0's Wayland and Firefox decisions

Accepted for the canonical Linux live profile. Reconcile JoshOS-Stage0 at 44b40f7
ADRs 0002–0005 with the Linux product decision here. Keep the browser shell as
a reference. Use greetd, labwc, Waybar, Fuzzel, native tools and Firefox for
the real session. Do not expose the prototype's privileged web bridge. Use
NetworkManager directly. No passwordless sudo or live remote login.

The live test uses an explicit virtual machine identity and a disposable
JOSH-DATA volume. Proof must come from a working Wayland connection, mapped
clients, network requests and Firefox state observed across real boots. CI
media evidence is separate from audible output and physical laptop acceptance.
