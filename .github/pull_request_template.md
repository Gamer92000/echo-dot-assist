<!-- Thanks! Please fill this in; delete what does not apply. The code of conduct: CODE_OF_CONDUCT.md. -->

## What it does

<!-- What changes for someone using the Echo, and why. -->

Fixes #

## Tested

<!-- On which Echo (model and Fire OS build), for how long, what you tried. "PC tests only" is fine, but say so. -->

- Echo:
- Tests run: <!-- e.g. make unit, .venv/bin/python tests/run.py, the tests for this area -->

## Checklist

- [ ] `CHANGELOG.md`, `PLAN.md` and the wiki's page in `docs/wiki/` say what changed, where users see a difference
- [ ] No model `#ifdef`s in shared code: a difference between models is a `struct board` field, a `device.conf` variable or a backend
- [ ] No Amazon firmware, nothing derived from it, and no keys or secrets in the change
- [ ] Code of others that ships in a binary has its notice in `NOTICE`
- [ ] New listening ports stay in 16384–32767
