# Fast battle input

With `"fast_input": true` a strategy plays several actions in one pause and lets the game run only for as many frames as they need. This page is for people who write such strategies. All other fields work as in the [ordinary strategy format](../../docs/en-us/protocol/copilot-schema.md).

## Fields

If a rule below is broken, the strategy is not loaded, and the log names the action and the rule. Actions are counted from 0. Whole numbers are written without a decimal point: `6.0`, `"6"` and `null` are refused.

| Field | Where | Type and limits | Default |
| --- | --- | --- | --- |
| `fast_input` | top level | `true` or `false` | `false` |
| `chain` | action | `true` or `false` | `false` |
| `advance` | action | whole number, 0 or more | 0 |
| `until` | action | object, see below | none |
| `expect_frames` | action with `chain` | whole number, 1 to 18000 | none |
| `cost_changes` | action | whole number | 0 |

- `chain` runs the action in the same pause as the one before it. It waits until the skill is ready or the card can be deployed, so no other condition is needed. Only `Deploy`, `Skill` and `Retreat` can be chained, and only to one of these. The first action cannot be chained. A chained action cannot have `kills`, `costs`, `cooling`, `elapsed_time`, `pre_delay` or `post_delay`: put them on the first action of the chain.
- `advance` lets that many game frames pass before the action.
- `until` steps the game until a part of the screen looks like a picture.
- `expect_frames` says about how many game frames after the action before it this one becomes possible. Until shortly before that the game runs at normal speed instead of being stepped. The number never starts the action, and a wrong one costs only time.
- `cost_changes` on a chained action waits until the DP has changed by at least that much since the action before it was done: up if positive, down if negative. DP also rises by itself, so choose a number that only the expected change reaches in time. On any other action it works as in ordinary strategies.

`advance` and `until` work only on `Deploy`, `Skill` and `Retreat`, chained or not. When they count from depends on the action:

- A chained action first does `advance`, then `until`, and then waits for its skill or card and for `cost_changes`. That last wait ends at the latest after 900 frames plus `expect_frames`.
- The first action of a chain, and any action that is not chained, first waits the ordinary way with the game running: for its conditions, `pre_delay`, and its skill or card. Only then is the game paused, and `advance` and then `until` are done.

An action that cannot be done in the pause is done the ordinary way, and the rest of the chain goes on in a new pause.

`until` has these fields:

| Field | Type and limits | Default |
| --- | --- | --- |
| `image` | PNG as base64, exactly as large as `rect`, not almost a single colour | required |
| `rect` | `[x, y, w, h]`, whole numbers, inside 1280x720 | required |
| `threshold` | 0 to 1, how well the picture has to fit | 0.9 |
| `max_frames` | whole number, 1 or more: how many frames to step at most | 60 |

## Example

Texas is deployed, uses her skill, and retreats once its DP has arrived. Then Bagpipe takes her tile. All of it is one chain.

```json
{
  "stage_name": "1-7",
  "minimum_required": "v4.0.0",
  "fast_input": true,
  "doc": { "title": "Fast input example", "details": "Shows the fields, not a clear." },
  "opers": [
    { "name": "德克萨斯", "skill": 2, "skill_usage": 0 },
    { "name": "风笛", "skill": 3, "skill_usage": 0 }
  ],
  "groups": [],
  "actions": [
    { "type": "Deploy", "name": "德克萨斯", "location": [3, 2], "direction": "Right" },
    { "type": "Skill", "name": "德克萨斯", "chain": true, "expect_frames": 290 },
    { "type": "Retreat", "name": "德克萨斯", "chain": true, "cost_changes": 6 },
    { "type": "Deploy", "name": "风笛", "location": [3, 2], "direction": "Right", "chain": true, "advance": 2 }
  ]
}
```

## Choosing expect_frames

The game has 30 frames a second at 1x. Count from the moment the action before is done:

- Skill that charges by itself: missing SP / SP per second x 30.
- Card: missing DP / DP per second x 30, or the redeployment time in seconds x 30 if that is longer.

Without buffs both rates are 1 per second. Add every buff that works during the wait: SP, DP and changed costs. For example, 12 missing SP at 1.2 SP per second take 300 frames.

Then go slightly lower, for example to 290:

- Too low costs a few more steps, which take real time but no game time.
- Too high can cost up to 150 frames, which is 5 s of game time. Until the number is nearly reached, the game runs in parts of up to 150 frames, and the action is checked only after each part.

After a run, `debug/asst.log` has a line `run_fast_chain | action <number>` for each of these actions. Its `waited_frames` is the number of frames that passed, which is a good number to start from.

## Choosing until pictures

`probe.py` takes the picture from the running game. It needs adb and a 1280x720 screen. Set `MAA_SERIAL` to the emulator's adb address, and `MAA_ADB` to the adb program if it is not on the path.

1. Pause the game at the moment to wait for.
2. Tap the first card from the left that is not on cooldown, or the first card if all are. MAA does the same before it compares, and this moves the camera. Only with an empty hotbar is nothing selected.
3. Run `python tools/fast_battle/probe.py shot` and find the area in the saved picture.
4. Run `python tools/fast_battle/probe.py capture X Y W H` and read its warnings. Paste the middle line of what it prints into the action.

Choose a small area with clear detail that looks like this only at the right moment. Leave out anything else that moves. MAA looks for the picture at most 4 pixels away from its place.

## Limits

- Only minitouch on MuMu at 30 fps and 1x was measured. At 2x, `expect_frames` is less exact: the game is stepped from about 2 s before the number.
- When a battle starts, MAA reads from the screen whether it runs at 2x. On the EN client this was checked only at 1x.
- The touch mode must be able to send timed touches. ADB Input, MaaFwAdb and PlayTools cannot: the log says so, and the strategy runs the ordinary way, without `advance` and `until`.
- A pause by hand is undone.
- If a story dialog covers the pause button after Stop, the game can stay paused.
- After `BulletTime`, a `Skill` or `Retreat` needs a `name` or a `location`. Without them, its whole chain runs the ordinary way and ignores `advance`, `until` and `chain`.
- A summon that costs no DP and has more than one left is not seen to be deployed in the pause, so it falls back to the ordinary way.
- `game_ms` in the log is -1 until the strategy has run `ResetStopwatch`. From then on `elapsed_time` counts game time, without the pauses.
- SSS strategies do not support these fields. MAA refuses an SSS file with `fast_input`, but the app can drop the fields before that, and then it runs as an ordinary one.

## Merging an upstream release

Code of two upstream files was moved into new functions. An upstream change there can conflict, or land next to the moved copy without a conflict. After a merge, compare these with upstream:

| File in `src/MaaCore/Task` | Upstream function | Moved to |
| --- | --- | --- |
| `BattleHelper.cpp` | `update_deployment_` | `set_card_name` |
| `BattleHelper.cpp` | `deploy_oper` | `calc_direction_swipe`, `record_deployment` |
| `BattleHelper.cpp` | `retreat_oper` | `forget_oper_at` |
| `BattleHelper.cpp` | `click_skill` | `is_skill_button_ready` |
| `Miscellaneous/BattleProcessTask.cpp` | `do_action` | `perform_action` |
| `Miscellaneous/BattleProcessTask.cpp` | `wait_condition` | `wait_deployable` |

- A new touch controller has to report `ControlFeat::TIMED_TOUCH` if `run_touch_steps` works with it. Otherwise `fast_input` is refused there.
- Never push an upstream `v*` tag to the fork, and never use `git push --tags`: such a tag starts the whole release pipeline. The test workflow fetches the tags it needs by itself.
