# Troubleshooting

| You see | Do this |
|---|---|
| `package.lock: external dependency 'ui' ... needs blood pkg lock` | Run `blood pkg lock` in this folder. It downloads Blood's `ui` package |
| `run retake from <retake folder>/build/retake` | Build with `-o build/retake` and run that file |
| `this song holds code that is not trusted` | Ask the user. Then `build/retake trust SONG` |
| `no mark is waiting` / exit 2 from `next` | Run `next` again, or run it in the background without `--timeout` |
| `no mark is in work` | Run `next` before `check` |
| `FAIL compile` | Read the compiler lines. Fix the file in `instruments/` |
| `FAIL lost sound` | A lane that the mark does not name lost sound, or a note makes no sound. Undo that part |
| `FAIL clipping` | Lower the `level` of the notes or the gain in the instrument |
| `FAIL scope` | You changed `rules.json` or a `.blood` file outside `instruments/`. Put it back |
| `FAIL held` | A held value differs from the value at `next`. See below |
| `FAIL reach` | The sound changed outside the scope. Put the named places back, or split the pattern. See "The scope" in SKILL.md |
| `the scope changed after the check` | Run `check` again, then `offer` |
| `the person set the scope` | Keep that scope, or use `retake ask` |
| `the song changed after the check` | Run `check` again, then `offer` |
| `is a link` | A song folder must hold real files. Replace the link with a copy |
| A command was killed | Run it again. `next` returns the same mark |
| The window shows old sound | `build/retake open SONG` renders the current take |

## FAIL held

If you changed `mixer.json`, restore the value.
If the user moved the held control while you worked, ask them to confirm. Then delete `SONG/.retake/claim.json`, run `next` again, and run `check`.

## Start again

`SONG/cache/` and `SONG/.retake/` can be deleted. `build/work/` holds the built song programs and can be deleted. Do not delete `takes/` or `marks/`.
