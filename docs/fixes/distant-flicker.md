# Less flicker on distant buildings

`[fixes] distant_flicker`, 1 (off) by default. Source: `src/near_plane.c`. Steam build 26635214.

## Symptom

Windows and corner stones on buildings far away jump between two looks from frame to frame, also when
the player stands still. Seen on the tall hotel left of the Monument Island statue, at 3840x2160.

## Cause

Two surfaces nearly at the same depth (z-fighting). It is not missing anti-aliasing: whole window areas
change, with wedge-shaped edges. The model detail and object draw distances of Advanced Configurator make
no difference (4 against 1).

The camera's projection (RVA `0x392F00`) has no far limit: z is 0.999 and the near limit times -0.999. The
precision far away then grows in step with the near limit. All five users of that limit get it from RVA
`0x392690`:

| | |
|---|---|
| Object at camera +0x240 set | float at +0x220 of it |
| Otherwise | 10.0 |

In game it was 10.

## Change

The function is replaced (19 bytes checked first) with one that returns the same value times
`distant_flicker`, 1 to 10, when it is the normal 10. Any other value is the game's own choice and is
returned as it is. The ini is read again every two seconds, so it can be tuned in play.

Higher is steadier far away, but what is closer to the camera than the limit is not drawn. With 2 the
limit is 20 units.

## The sniper rifle's sight

Reported 2026-12-23 with factor 2: aiming with the sniper rifle zooms, but shows no sight; it appears for a
moment after a shot. In that session's log the game's limit goes from 10 to 15 for a few seconds at a
time, and the fix made that 30. The likely reason is that the sight is nearer than 30 units and the recoil
moves it. Since then only the normal limit is multiplied. Seen in the game on 2026-12-23: the sight is there.

## Verified

2026-12-20, one save, same session, series of close-ups of the hotel:

| Factor | Close-ups | Windows |
|---|---|---|
| 1 | 8 | change in 2 to 3 of them |
| 2 | 8 + 16 | the same in all |
| 4 | 8 | the same in all |

With 2, a melee swing and standing against a railing show nothing cut open; with 4, the pistol, also crouched.
Not tried: aiming, vigors, other weapons, scripted scenes, sky-lines, walls up close, the DLCs, and
effects that read the depth (fog, ambient occlusion) beyond looking at this view.
