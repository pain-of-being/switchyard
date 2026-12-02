"""Keep Forest Colony's donor drops and provide grounded capsule clearance at three tree trunks."""

# UE centimetres. Each displacement is the shortest measured from the donor XY with
# 4 cm of clearance around the 250 cm movement capsule, resting on the native terrain.
# Several game modes use the same XY at different insertion altitudes.
LANDINGS = (
    ((175422.61, -98514.01), (-15.06, 13.44), 4, "Clear the placed broken megatree trunk."),
    ((1716.26, 115043.31), (-96.43, 33.00), 4, "Clear the intact conifer trunk."),
    ((10540.23, 188534.28), (-162.07, -53.98), 1, "Clear the standing dead conifer trunk."),
)


def annotate(sites):
    """Add optional deployment positions while retaining each original marker and heading."""
    drops = {}
    for name, site in sites.items():
        if name.startswith("Drop_"):
            x, y, _ = site["cm"]
            drops.setdefault((round(x, 2), round(y, 2)), []).append(site)

    for xy, _, count, _ in LANDINGS:
        found = len(drops.get(xy, ()))
        if found != count:
            raise ValueError(f"Forest Colony has {found} drop markers at {xy}, expected {count}")

    for xy, (dx, dy), _, reason in LANDINGS:
        for site in drops[xy]:
            x, y, z = site["cm"]
            site["landing_cm"] = [round(x + dx, 4), round(y + dy, 4), z]
            site["landing_reason"] = reason
    return sites
