# Profiles

Profiles contain everything PSPRecomp needs for a particular title without contaminating the reusable framework with game-specific addresses or behavior.

A profile is selected at configure time:

```bash
cmake -S . -B out/<profile> -DPSPRECOMP_PROFILE=<profile>
```

P3P3DS: the upstream GTA: Vice City Stories profile (`profiles/vcs`) is not part of this copy; P3P3DS does not build it (#151). See `docs/PROFILE_GUIDE.md` before adding a title.
