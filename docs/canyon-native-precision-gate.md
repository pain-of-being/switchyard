# Headless Canyon native precision firing gate

Enable `bNativePrecisionGate=1` in the doctrine for each team that should use the native-style muzzle check. For a controlled comparison of ridge-assisted and standard pilots, enable it on both sides. The default is off. This option changes the headless simulator. Windows already checks bot firing lanes in `ARangeWalker::UpdateWeapons`.

The implementation checks straight PPC and Gauss projectiles at the actual arsenal update. Each online mount uses its own group membership, alpha, the held trigger and the arsenal’s queued group requests. A cooling mount is checked when its cycle falls within the current physics step plus the native 1/120 s allowance. A charging Gauss requires an explicit release for that mount. The arsenal retains control over charge, hold, cancel, ammo and physical emission.

The gate traces the free-arm or torso optic, then tests the actual fitted muzzle ray. A visible walker supplies its measured surface depth plus 1 cm. For a shot into open space, the gate uses the commanded aim distance, subtracts the muzzle’s projection ahead of the eye and allows 400 cm for the near face of the intended target. The weapon’s maximum reach caps both tests. An early terrain or friendly-body intersection blocks that mount. Another enemy along the lane is a permissible first contact. Independent arm and torso optics share their respective ray results across mounts.

When this gate is active, it supplies the per-mount mask for the entire configured team. A ridge pilot still refines its jump, aim and trigger commands through the existing ridge controller. Its older ridge-only muzzle mask is bypassed. Teams with this option off follow their usual control path. The gym’s own collision geometry, sight axes and simulation timing determine the headless rays. Other weapon families continue through the existing arsenal behavior.

Build and run the physical regression from the project root.

```sh
g++ -std=c++20 -O2 -ISource/MechPrototype tests/canyon_gunnery_tests.cpp Source/MechPrototype/ChassisModel.cpp -o /tmp/canyon-gunnery
/tmp/canyon-gunnery
```
