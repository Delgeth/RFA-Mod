# Campaign script readers (Python, no dependencies)

Used to see how the campaign's missions do things, so the mission builder does them the same way.

- `vpp.py`: packfiles (vpp_pc / str2_pc, version 6; compressed and condensed).
- `zone.py`: zone and layer files (objects, properties; the class and property name hashes).
- `logic.py`: logic_handler_buffer (version 11): state machines, timelines, calls and conditions.

Example: every call of a function in the campaign's mission layers

```python
import vpp, zone, logic
P = vpp.Packfile(open('build/pc/cache/missions.vpp_pc', 'rb').read())
H = zone.phash('logic_handler_buffer')
for e in P.entries:
    if e[0].endswith('.str2_pc'):
        c = vpp.Packfile(P.read_entry(e))
        for ce in c.entries:
            if ce[0].endswith('.layer_pc'):
                for o in zone.read_zone(c.read_entry(ce)):
                    if H in o.props:
                        for name, args, result in logic.calls(logic.read(o.props[H][1])):
                            if name == 'sf_of_spawn_vehicle': print(e[0], args)
```
Names for hashes: hash every string in the game's exe (`zone.phash` for properties, `zone.chash` for classes).
