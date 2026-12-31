# Fork rules

@AGENTS.md

## Always fix the root cause

Never patch code just to make it work.

1. Reproduce the problem and find why it happens before changing code. If the cause is still unknown, say so and keep looking; do not ship a guess.
2. Fix it where it starts, even if that is another file or an earlier step. Do not add a retry, delay, special case, swallowed error or looser check that only hides it.
3. Add a test that fails because of the cause and passes with the fix.
4. Start the commit subject with `Fix` and give the cause in the message: `Root cause: <why it happened>`.
5. If the cause is outside this repository (the game, the emulator, a library), say that in the code and handle it openly.

Run `python tools/root_cause/lint.py` before committing (`git add` new files first). It flags the usual signs of a patched symptom in this fork's changes, and CI runs it on every push. If a flagged line really is the right fix, explain it on that line or the one above with `root-cause: <reason>`. Never use that to get past the check.
