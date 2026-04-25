"""
Auto-runs at editor startup. Imports the cavern-walls PNG set as .uasset
textures and assembles a PBR material at /Game/M_CavernWalls. Idempotent —
only does the work if the material doesn't already exist. The C++ procedural
cave loads /Game/M_CavernWalls at runtime.
"""

import os
import unreal


PACKAGE_DIR  = "/Game/Materials"
MATERIAL_NAME = "M_CavernWalls"
MATERIAL_PATH = f"{PACKAGE_DIR}/{MATERIAL_NAME}"
TEXTURE_DIR   = "/Game/Textures"

PROJECT_DIR  = unreal.SystemLibrary.get_project_directory()
SOURCE_DIR   = os.path.join(PROJECT_DIR, "Content", "Source", "Textures")

TEXTURE_FILES = {
    "T_CavernWalls_Albedo":    "cavern-walls_albedo.png",
    "T_CavernWalls_Normal":    "cavern-walls_normal-dx.png",
    "T_CavernWalls_Roughness": "cavern-walls_roughness.png",
    "T_CavernWalls_AO":        "cavern-walls_ao.png",
    "T_CavernWalls_Height":    "cavern-walls_height.png",
}


def _ensure_dir(path: str):
    if not unreal.EditorAssetLibrary.does_directory_exist(path):
        unreal.EditorAssetLibrary.make_directory(path)


def _import_texture(asset_name, file_name):
    asset_path = f"{TEXTURE_DIR}/{asset_name}"
    if unreal.EditorAssetLibrary.does_asset_exist(asset_path):
        return unreal.EditorAssetLibrary.load_asset(asset_path)

    src = os.path.join(SOURCE_DIR, file_name)
    if not os.path.exists(src):
        unreal.log_warning(f"[CavernWalls] missing source texture: {src}")
        return None

    # Force the legacy TextureFactory rather than Interchange. Interchange's
    # PNG import path on macOS asserts in commandlet mode (no Slate app).
    factory = unreal.TextureFactory()

    task = unreal.AssetImportTask()
    task.set_editor_property("automated", True)
    task.set_editor_property("destination_path", TEXTURE_DIR)
    task.set_editor_property("destination_name", asset_name)
    task.set_editor_property("filename", src)
    task.set_editor_property("replace_existing", True)
    task.set_editor_property("save", True)
    task.set_editor_property("factory", factory)

    tools = unreal.AssetToolsHelpers.get_asset_tools()
    tools.import_asset_tasks([task])
    asset = unreal.EditorAssetLibrary.load_asset(asset_path)

    # Match compression to material sampler type:
    #   Normal       → TC_NORMALMAP    + SAMPLERTYPE_NORMAL
    #   single-chan  → TC_GRAYSCALE    + SAMPLERTYPE_LINEAR_GRAYSCALE
    #   color        → TC_DEFAULT      + SAMPLERTYPE_COLOR (sRGB on)
    if asset is not None:
        if "Normal" in asset_name:
            asset.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
            asset.set_editor_property("srgb", False)
        elif any(k in asset_name for k in ("Roughness", "AO", "Height", "Metallic")):
            asset.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_GRAYSCALE)
            asset.set_editor_property("srgb", False)
        unreal.EditorAssetLibrary.save_asset(asset_path)
    return asset


def _build_material(textures: dict):
    if unreal.EditorAssetLibrary.does_asset_exist(MATERIAL_PATH):
        return unreal.EditorAssetLibrary.load_asset(MATERIAL_PATH)

    factory = unreal.MaterialFactoryNew()
    tools   = unreal.AssetToolsHelpers.get_asset_tools()
    mat     = tools.create_asset(MATERIAL_NAME, PACKAGE_DIR, unreal.Material, factory)
    if mat is None:
        unreal.log_error("[CavernWalls] failed to create Material asset")
        return None

    mlib = unreal.MaterialEditingLibrary

    # Triplanar-ish: simple TexCoord with a tiling parameter.
    tex_coord = mlib.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate, -1100, 0)
    tex_coord.set_editor_property("u_tiling", 1.0)
    tex_coord.set_editor_property("v_tiling", 1.0)

    tile_param = mlib.create_material_expression(mat, unreal.MaterialExpressionScalarParameter, -1100, 200)
    tile_param.set_editor_property("parameter_name", "Tiling")
    tile_param.set_editor_property("default_value", 0.6)

    multiply_uv = mlib.create_material_expression(mat, unreal.MaterialExpressionMultiply, -900, 100)
    mlib.connect_material_expressions(tex_coord, "", multiply_uv, "A")
    mlib.connect_material_expressions(tile_param, "", multiply_uv, "B")

    def sampler(asset_name, x, y, sample_type):
        tex_node = mlib.create_material_expression(mat, unreal.MaterialExpressionTextureSample, x, y)
        if textures.get(asset_name):
            tex_node.set_editor_property("texture", textures[asset_name])
        tex_node.set_editor_property("sampler_type", sample_type)
        mlib.connect_material_expressions(multiply_uv, "", tex_node, "UVs")
        return tex_node

    albedo = sampler("T_CavernWalls_Albedo",    -600, -300, unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    normal = sampler("T_CavernWalls_Normal",    -600,    0, unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    rough  = sampler("T_CavernWalls_Roughness", -600,  300, unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_GRAYSCALE)
    ao_t   = sampler("T_CavernWalls_AO",        -600,  600, unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_GRAYSCALE)

    # Tint multiplier so we can dial darkness without re-authoring the texture.
    tint = mlib.create_material_expression(mat, unreal.MaterialExpressionVectorParameter, -350, -300)
    tint.set_editor_property("parameter_name", "Tint")
    tint.set_editor_property("default_value", unreal.LinearColor(0.85, 0.78, 0.68, 1.0))

    tinted = mlib.create_material_expression(mat, unreal.MaterialExpressionMultiply, -150, -300)
    mlib.connect_material_expressions(albedo, "RGB", tinted, "A")
    mlib.connect_material_expressions(tint, "", tinted, "B")

    mlib.connect_material_property(tinted, "", unreal.MaterialProperty.MP_BASE_COLOR)
    mlib.connect_material_property(normal, "RGB", unreal.MaterialProperty.MP_NORMAL)
    mlib.connect_material_property(rough,  "R",   unreal.MaterialProperty.MP_ROUGHNESS)
    mlib.connect_material_property(ao_t,   "R",   unreal.MaterialProperty.MP_AMBIENT_OCCLUSION)

    mlib.recompile_material(mat)
    unreal.EditorAssetLibrary.save_asset(MATERIAL_PATH)
    unreal.log(f"[CavernWalls] created {MATERIAL_PATH}")
    return mat


def main():
    # In -game mode the EditorAssetLibrary functions are not safe to call
    # (their UClass entries aren't fully registered) — calling does_asset_exist
    # crashes in FSubsystemCollectionBase::GetSubsystemInternal. We only need
    # this script to run in editor or commandlet mode for asset bootstrap.
    import sys
    is_game_mode = any(a == "-game" for a in sys.argv)
    if is_game_mode:
        return

    if unreal.EditorAssetLibrary.does_asset_exist(MATERIAL_PATH):
        return
    _ensure_dir(TEXTURE_DIR)
    _ensure_dir(PACKAGE_DIR)
    textures = {name: _import_texture(name, fname) for name, fname in TEXTURE_FILES.items()}
    _build_material(textures)


try:
    main()
except Exception as e:
    unreal.log_error(f"[CavernWalls] init failed: {e}")
finally:
    # If we were launched via `-run=pythonscript` (bootstrap mode), quit the
    # editor so the caller can move on to launching the game. The presence
    # of the `-bootstrap-cavewalls` token on argv distinguishes the bootstrap
    # invocation from a normal editor open.
    import sys
    if any("bootstrap-cavewalls" in a for a in sys.argv):
        unreal.SystemLibrary.quit_editor()
