# Local saber contact on static props

A mod can put a fading mark on the actual polygon that sparked, even on a sloping or rotated prop. The engine supplies geometry. The mod chooses whether to draw anything, its materials, lifetime and budget. Stock content needs no changes.

## Opt in

Use `flags=0x640` on a **class COG** on the wall spark template or its immediate `creatething` child. This combines LOCAL, NOSYNC and SURFACE_CONTACT (0x400). SERVER scripts are excluded. Read everything in the existing `created` handler before making other calls. A busy shared handler skips this optional event to avoid overwriting active message state. There is no extra message, persistent contact cache or new verb.

| GetSenderID() | Meaning |
| --- | --- |
| 0 | Ordinary creation. Keep the existing behavior for world surfaces and engines without this feature. |
| -1 | A thing sparked but no usable static face was found. Skip this mark. |
| Positive | One-based face number across the meshes of geoset 0, scoped to this object and model. |

For a positive result, `GetSenderRef()` is the newly created effect and `GetSourceRef()` is the struck thing. Parameters 0 through 2 form the outward unit normal in world space. Parameter 3 is a conservative distance in world units from the contact to the nearest polygon edge line. Keep the whole footprint inside that radius. A very small triangle may have no usable room.

## Placement

Read the effect position immediately. The collision code transforms a point into model space with the transpose of the orientation. In the renderer the inverse trip uses the original orientation. Rounded direction vectors can introduce a small difference. To reproduce the rendered point, use the prop position P, the effect position S and the prop's right, look and up vectors R, L and U.

```text
D = S - P
surfacePoint = P + R * dot(D,R) + L * dot(D,L) + U * dot(D,U)
```

Add a small outward bias along the supplied normal to avoid flicker. Limit the number of local effects and expire them. Before joining or refreshing marks, check the object's signature, model, pose, visibility and face. Recheck those properties during the lifetime of a mark. A thing index can be reused.

## Limits and regression checks

This follows the existing zero-radius saber contact and spark throttle. It accepts face-colliding COG props with no attachment, puppet or active path, including stationary path props with zero frames. The rendered mesh must agree with the unposed collision mesh. Hidden objects, displaced hierarchy nodes, other geosets, translucent faces, actors, edge-only hits and sphere-only contacts are unsupported. It does not clip a decal across multiple triangles.

Test a sloped face and a rotated polygon in both games. Check resting contact, sideways movement and retreat. Confirm that hiding the prop clears the mod's effect. With the flag removed, check that the existing spark and world behavior remain. With the flag on an older engine, verify that ID zero still reaches the mod's fallback. No gameplay state, packet format or lag compensation changes are required.
