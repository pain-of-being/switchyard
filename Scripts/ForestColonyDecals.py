"""Place stock Forest Colony environmental decals without adding a collision surface."""

import unreal as ue

from ImportRangeLook import asset, assets, custom, edit, node, prop, wire


def finishes(decals, images, mats, finish_instance):
    if not decals["materials"]:
        return {}
    master = asset(mats, "M_ForestDecal", ue.Material, ue.MaterialFactoryNew())
    edit.delete_all_material_expressions(master)
    master.set_editor_property("material_domain", ue.MaterialDomain.MD_DEFERRED_DECAL)
    master.set_editor_property("blend_mode", ue.BlendMode.BLEND_TRANSLUCENT)
    sample = node(
        master,
        ue.MaterialExpressionTextureSampleParameter2D,
        -1180,
        -280,
        parameter_name="Image",
        texture=images[next(iter(decals["materials"].values()))["image"]],
    )
    tint = node(
        master,
        ue.MaterialExpressionVectorParameter,
        -1180,
        -110,
        parameter_name="Tint",
        default_value=ue.LinearColor(1, 1, 1, 1),
    )
    rgb = node(master, ue.MaterialExpressionMultiply, -580, -260)
    wire(sample, rgb, "A")
    wire(tint, rgb, "B")
    prop(rgb, "BASE_COLOR")
    opacity = node(
        master, ue.MaterialExpressionScalarParameter, -1180, 70, parameter_name="Opacity", default_value=1.0
    )
    # Mechs and wreckage already write positive thermal stencils. Protect only their visible pixels;
    # a target behind a rock must not cut a silhouette out of the rock's decal.
    inputs = {"Alpha": sample, "Opacity": opacity}
    for index, (key, source) in enumerate(
        (("Depth", "PPI_SCENE_DEPTH"), ("MarkedDepth", "PPI_CUSTOM_DEPTH"), ("Marked", "PPI_CUSTOM_STENCIL"))
    ):
        inputs[key] = node(
            master,
            ue.MaterialExpressionSceneTexture,
            -1180,
            220 + index * 140,
            scene_texture_id=getattr(ue.SceneTextureId, source),
        )
    alpha = custom(
        master,
        "Native decal alpha on static surfaces",
        "float protectedPixel = step(.5, Marked.r) * step(MarkedDepth.r, Depth.r + 3.0);\n"
        "return Alpha * Opacity * (1.0 - protectedPixel);",
        ue.CustomMaterialOutputType.CMOT_FLOAT1,
        inputs,
        -570,
        160,
    )
    wire(sample, alpha, "Alpha", "A")
    prop(alpha, "OPACITY")
    edit.recompile_material(master)
    if not assets.save_loaded_asset(master, False):
        raise RuntimeError("Could not save Forest Colony decal master")
    return {
        label: finish_instance(
            label,
            master,
            dict(
                Image=images[info["image"]], Tint=ue.LinearColor(*info["tint"], 1.0), Opacity=info["opacity"]
            ),
        )
        for label, info in decals["materials"].items()
    }


def place(decals, materials, spawn):
    for item in decals["projectors"]:
        actor = spawn(ue.DecalActor, f"Forest decal {item['source_offset']}", "Native2017Decal")
        component = actor.get_component_by_class(ue.DecalComponent)
        component.set_editor_property("decal_size", ue.Vector(*item["half_size_cm"]))
        component.set_sort_order(item["sort_order"])
        component.set_decal_material(materials[item["material"]])
        actor.set_actor_location_and_rotation(
            ue.Vector(*item["centre_cm"]), ue.Quat(*item["rotation"]).rotator(), False, True
        )
        component.set_mobility(ue.ComponentMobility.STATIC)
    ue.log(f"Forest Colony placed {len(decals['projectors'])} archived deferred decals")
