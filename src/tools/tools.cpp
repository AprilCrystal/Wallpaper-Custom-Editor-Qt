// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "tools.h"
#include "project/web.h"
#include "scene/properties.h"
#include "scene/blend.h"
#include "scene/scripts.h"
#include "scene/timeline.h"
#include "scene/camerapath.h"
#include "scene/watchpoints.h"
#include "preview/projection.h"
#include "preview/media.h"
#include <QScopedValueRollback>
#include "gui/window.h"
#include "gui/rigcanvas.h"
#include "scene/assets.h"
#include "scene/authoring.h"
#include "scene/typography.h"
#include "scene/effects.h"
#include "scene/effectprogram.h"
#include "scene/components.h"
#include "scene/particles.h"
#include "scene/audio.h"
#include "scene/rigbuild.h"

#include <QCryptographicHash>
#include <QPainter>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <algorithm>

namespace wpe {
using pkg::Error;
namespace {
QJsonArray definitions(bool mcp)
{
    const QJsonObject str{{"type", "string"}};
    const QJsonObject file{{"type", "string"}, {"minLength", 1}};
    const QJsonObject boolean{{"type", "boolean"}};
    const QJsonObject id{{"type", "integer"}, {"minimum", 0},
                         {"description", "Object ID. Omit for scene scope."}};
    const QJsonObject pointer{{"type", "string"}, {"description", "JSON Pointer relative to ID or scene root."}};
    const QJsonObject scalar{{"type", QJsonArray{"string", "boolean", "number"}}};
    const QJsonObject user{{"type", QJsonArray{"string", "object", "null"}},
                           {"description", "Control key, {name,condition}, or null to remove a user binding."},
                           {"properties", QJsonObject{{"name", file}, {"condition", str}}},
                           {"required", QJsonArray{"name"}}, {"additionalProperties", false}};
    QJsonArray tools;
    auto add = [&](QString name, QString desc, QJsonObject props = {}, QJsonArray required = {}) {
        const QJsonObject schema{{"type", "object"}, {"properties", props}, {"required", required},
                                 {"additionalProperties", false}};
        tools.append(QJsonObject{{"name", name}, {"description", desc}, {"inputSchema", schema}});
    };
    add("pkg_list", "List a PKG index and its data offset.", {{"input", file}}, {"input"});
    add("pkg_extract", "Extract one named entry to a new file.",
        {{"input", file}, {"entry", file}, {"output", file}}, {"input", "entry", "output"});
    add("pkg_unpack", "Unpack a PKG into a new workspace.", {{"input", file}, {"output", file}}, {"input", "output"});
    add("pkg_pack", "Pack a workspace into a new PKG.", {{"input", file}, {"output", file}}, {"input", "output"});
    const QJsonObject dimension{{"type", "integer"}, {"minimum", 16}, {"maximum", 8192}};
    const QJsonObject color{{"type", "string"}, {"pattern", "^#[0-9a-fA-F]{6}$"}};
    auto record=[&](const QString &name,QString desc,QJsonObject fields={},QJsonArray required={}) {
        fields.insert("type",QJsonObject{{"type","string"},{"enum",QJsonArray{"scene","video","web"}},
                                       {"default","scene"}});
        desc+=" Choose type=scene (default), video or web. Each kind has its own directory and settings.";
        add(name,desc,fields,required);
    };
    record("recovery_configure","Use a private subfolder inside an existing writable local directory for this session. "
        "Autosave every 5 to 3600 seconds while dirty. Use 0 for manual checkpoints only.",
        {{"directory",file},{"intervalSeconds",QJsonObject{{"type","integer"},{"minimum",0},{"maximum",3600}}}},
        {"directory","intervalSeconds"});
    record("recovery_status","Read the autosave setting, pending edits, background progress, last key and errors.");
    record("recovery_save","Commit a durable manual checkpoint. Preserves unsaved assets and the current undo position.");
    record("recovery_list","List this directory's recovery points. Other active sessions cannot be restored or removed.");
    record("recovery_check","Verify document and asset checksums and inspect resource dependencies without changing the open document. Use root only for scenes.",
        {{"key",file},{"root",file}},{"key"});
    record("recovery_restore","Open a verified independent dirty copy, without overwriting the source or starting a player.",
        {{"key",file},{"discard",boolean}},{"key"});
    record("recovery_remove","Remove the selected recovery point and any unshared assets. Requires confirm=true.",
        {{"key",file},{"confirm",boolean}},{"key","confirm"});
    record("recent_list","List recent projects in the configured local store, subject to current input permissions.");
    record("recent_open","Open one project by recent key. Rechecks current access and preserves unsaved changes unless discarded.",
        {{"key",file},{"discard",boolean}},{"key"});
    record("recent_forget","Forget the selected recent entry. Never deletes the project.",{{"key",file}},{"key"});
    add("scene_new", "Create a blank scene with a title, pixel dimensions and #RRGGBB background. "
                     "Explicit discard is required to replace an unsaved document.",
        {{"title", file}, {"width", dimension}, {"height", dimension}, {"background", color}, {"discard", boolean}},
        {"title", "width", "height", "background"});
    add("font_check","Check every stored text layer or one id. Report requested fonts, actual Qt glyph runs, fallback families, missing codepoints and bindings without evaluating scripts.",
        {{"root",file},{"id",id}});
    add("font_list","List packaged fonts, fonts from an optional manual engine root and installed aliases.",
        {{"root",file}});
    const auto between=[](double low,double high) {
        return QJsonObject{{"type","number"},{"minimum",low},{"maximum",high}};
    };
    const QJsonObject visual{{"name",file},{"color",color},{"opacity",between(0,1)},{"brightness",between(0,16)}};
    auto textStyle=visual;
    textStyle.insert("text",str);
    textStyle.insert("root",file);
    textStyle.insert("font",file);
    textStyle.insert("fontPath",file);
    textStyle.insert("pointSize",between(1,768));
    textStyle.insert("backgroundColor",color);
    textStyle.insert("backgroundBrightness",between(0,16));
    textStyle.insert("horizontal",QJsonObject{{"type","string"},{"enum",QJsonArray{"left","center","right"}}});
    textStyle.insert("vertical",QJsonObject{{"type","string"},{"enum",QJsonArray{"top","center","bottom"}}});
    for (const auto key : {"opaqueBackground","limitWidth","limitRows","ellipsis"}) textStyle.insert(key,boolean);
    for (const auto key : {"letterSpacing","lineSpacing"}) textStyle.insert(key,between(-1024,1024));
    for (const auto key : {"paddingX","paddingY"}) textStyle.insert(key,between(0,2048));
    textStyle.insert("maxRows",QJsonObject{{"type","integer"},{"minimum",1},{"maximum",2048}});
    textStyle.insert("maxWidth",between(1,32768));
    add("text_create","Add a native text layer. Choose font from font_list or embed a local fontPath.",textStyle,{"text"});
    textStyle.insert("id",id);
    add("text_style","Change only supplied text and typography defaults. Preserve scripts and bindings.",textStyle,{"id"});
    auto surface=visual;
    for (const auto key : {"width","height"}) surface.insert(key,QJsonObject{{"type","integer"},{"minimum",1},{"maximum",8192}});
    surface.insert("copyBackground",boolean);
    add("solid_create","Add a native solid color layer with editable resolution.",surface);
    add("compose_create","Add a native composition layer for effects on the background.",surface);
    surface.insert("id",id);
    add("surface_style","Edit the size and style of an existing solid or composition layer.",surface,{"id"});
    add("video_import","Import a local MP4 or Video project as a new editable image layer, preserving the original MP4 stream.",
        {{"path",file},{"name",str}},{"path"});
    add("image_import", "Import a local PNG, JPEG or BMP as a new selected layer. Omit name for the file stem.",
        {{"path", file}, {"name", str}}, {"path"});
    add("effect_list", "List available native effect templates and parameters from an explicit local assets root.",
        {{"root", file}}, {"root"});
    const QJsonObject parameter{{"type", QJsonArray{"number", "string"}}};
    const QJsonObject parameters{{"type", "object"}, {"additionalProperties", parameter}};
    add("effect_add", "Apply a template returned by effect_list to a layer and select that layer. "
                      "Supply parameter overrides as a JSON object using the template's keys.",
        {{"id", id}, {"root", file}, {"name", file}, {"parameters", parameters}}, {"id", "root", "name"});
    const QJsonObject index{{"type","integer"},{"minimum",0},{"maximum",2147483647}};
    add("rig_list","List scene image layers with puppet models. Reports unsupported files separately.",
        {{"root",file}});
    const auto unit=between(0,1), coord=between(-1000000,1000000);
    const QJsonObject influence{{"type","object"},{"required",QJsonArray{"bone","weight"}},
        {"properties",QJsonObject{{"bone",index},{"weight",unit}}},{"additionalProperties",false}};
    const QJsonObject strokePoint{{"type","object"},{"required",QJsonArray{"x","y"}},
        {"properties",QJsonObject{{"x",coord},{"y",coord}}},{"additionalProperties",false}};
    const QJsonObject rigStep{{"type","object"},{"required",QJsonArray{"op"}},{"additionalProperties",false},
        {"properties",QJsonObject{
            {"op",QJsonObject{{"type","string"},{"enum",QJsonArray{"vertex","weights","paint","bind","frame",
                "tween","clip","play","attach","detach"}}}},
            {"index",index},{"bone",index},{"clip",index},{"instance",index},{"frame",index},{"end",index},
            {"name",file},{"x",coord},{"y",coord},{"scaleX",between(-256,256)},{"scaleY",between(-256,256)},
            {"angle",between(-360000,360000)},{"follow",boolean},{"fps",between(1,240)},
            {"mode",QJsonObject{{"type","string"},{"enum",QJsonArray{"loop","single","mirror"}}}},
            {"easing",QJsonObject{{"type","string"},{"enum",QJsonArray{"linear","smooth"}}}},
            {"influences",QJsonObject{{"type","array"},{"minItems",1},{"maxItems",4},{"items",influence}}},
            {"points",QJsonObject{{"type","array"},{"minItems",1},{"maxItems",4096},{"items",strokePoint}}},
            {"radius",between(.001,1000000)},{"strength",between(-1,1)},{"rate",between(-32,32)},
            {"blend",unit},{"visible",boolean},{"additive",boolean},{"blendin",boolean},{"blendout",boolean},
            {"blendtime",between(0,3600)}}}};
    const QJsonObject rigSteps{{"type","array"},{"items",rigStep},{"minItems",1},{"maxItems",4096}};
    const QJsonObject segments{{"type","integer"},{"minimum",1},{"maximum",128}};
    const auto jointCoordinate=between(-100000,100000);
    const QJsonObject boneSpec{{"type","object"},{"required",QJsonArray{"x","y"}},{"additionalProperties",false},
        {"properties",QJsonObject{{"name",file},{"x",jointCoordinate},{"y",jointCoordinate},
            {"parent",QJsonObject{{"type","integer"},{"minimum",-1},{"maximum",62}}}}}};
    const QJsonObject motionSpec{{"type","object"},{"additionalProperties",false},
        {"properties",QJsonObject{{"name",file},{"fps",between(1,240)},
            {"lastFrame",QJsonObject{{"type","integer"},{"minimum",1},{"maximum",36000}}},
            {"mode",QJsonObject{{"type","string"},{"enum",QJsonArray{"loop","single","mirror"}}}}}}};
    const QJsonObject recipeSpec{{"type","object"},{"required",QJsonArray{"bones"}},{"additionalProperties",false},
        {"properties",QJsonObject{
            {"columns",segments},{"rows",segments},{"play",boolean},
            {"binding",QJsonObject{{"type","string"},{"enum",QJsonArray{"smooth","rigid"}}}},
            {"bones",QJsonObject{{"type","array"},{"minItems",1},{"maxItems",64},{"items",boneSpec}}},
            {"motions",QJsonObject{{"type","array"},{"minItems",1},{"maxItems",16},{"items",motionSpec}}}}}};
    add("rig_source","Validate a regular packaged image and return its content size, texture and source signature.",
        {{"id",id}},{"id"});
    add("rig_create","Convert an image to a private native mesh. The grid defaults to 12 by 8 cells. Bones use "
        "absolute centred coordinates, Y up. The first is the root. Later parents default to the previous index. "
        "Use smooth or rigid binding. Motion IDs start at 1, each defaults to 30 fps and lastFrame 60. "
        "The first motion is active unless play=false. Optional steps share one undo. Expected uses rig_source.",
        {{"id",id},{"recipe",recipeSpec},{"steps",rigSteps},{"expected",file},{"validateOnly",boolean}},{"id","recipe"});
    QJsonObject rigArgs{{"id",id},{"root",file},{"steps",rigSteps},{"recipe",recipeSpec}};
    add("rig_get","Inspect puppet hierarchy, mesh counts, motions and playback instances with original bindings. "
        "Optional recipe previews image conversion. Steps preview pending edits. Bind matrices are column-major.",rigArgs,{"id"});
    add("rig_edit","Apply a batch to one layer. Use model-space vertex index, up to 4 influences for weights, "
        "bone and stroke points for paint, or local bind/frame XY, angle (degrees) and scale. Tween frame to end. "
        "Use clip and instance IDs from rig_get, not array positions. Optional expected checks its signature.",
        {{"id",id},{"root",file},{"steps",rigSteps},{"expected",file},{"validateOnly",boolean}},{"id","steps"});
    rigArgs.insert("clip",index);
    rigArgs.insert("frame",index);
    add("rig_pose","Read a motion frame including local transforms and hierarchy joint positions. "
        "Omit clip for bind pose. Excludes runtime mixing, constraints and scripts.",rigArgs,{"id"});
    auto rigImage=rigArgs;
    rigImage.insert("vertex",index);
    rigImage.insert("bone",index);
    for (auto field : {"wire","texture","metadataOnly","weights","joints"}) rigImage.insert(field,boolean);
    for (auto field : {"width","height"})
        rigImage.insert(field,QJsonObject{{"type","integer"},{"minimum",96},{"maximum",4096}});
    rigImage.insert("output",file);
    rigImage.insert("theme",QJsonObject{{"type","string"},{"enum",QJsonArray{"dark","light"}}});
    rigImage.insert("zoom",between(.05,64));
    rigImage.insert("panX",coord);
    rigImage.insert("panY",coord);
    add("rig_preview","Render the static pose sheet with base texture UVs, wireframe, skeleton, optional "
        "weights for one bone, draft steps and pan/zoom. Runtime mixing and scripts require the native player.",
        rigImage,{"id"});
    rigArgs.insert("start",index);
    rigArgs.insert("triangleStart",index);
    rigArgs.insert("limit",QJsonObject{{"type","integer"},{"minimum",1},{"maximum",2048}});
    add("rig_mesh","Page vertices and triangles independently with their next offsets (default limit 256). "
        "Includes original UV and four influence slots and a static pose reference.",rigArgs,{"id"});
    add("effect_program","Read a WPE custom effect and its revision, or omit index for a new program, presets and available project textures.",
        {{"id",id},{"index",index}},{"id"});
    const QJsonObject programStage{{"type","object"},{"additionalProperties",false},
        {"required",QJsonArray{"key","inputs","scale","vertex","fragment"}},
        {"properties",QJsonObject{{"key",file},{"scale",QJsonObject{{"type","integer"},{"enum",QJsonArray{1,2,4,8}}}},
            {"inputs",QJsonObject{{"type","array"},{"minItems",1},{"maxItems",4},{"items",file}}},
            {"vertex",file},{"fragment",file}}}};
    const QJsonObject programSpec{{"type","object"},{"additionalProperties",false},{"required",QJsonArray{"name","passes"}},
        {"properties",QJsonObject{{"name",file},{"passes",QJsonObject{{"type","array"},{"items",programStage},{"minItems",1},{"maxItems",8}}}}}};
    add("effect_build","Write an undoable custom shader chain or validateOnly without running code. Set vertex to auto to project only the final pass. Inputs: last, source, earlier key or tex:materials/name.tex (secondary slots). "
        "Supply index and expected from effect_program to edit. A live preview executes shaders and needs trusted=true.",
        {{"id",id},{"index",index},{"expected",file},{"validateOnly",boolean},{"trusted",boolean},{"program",programSpec}},
        {"id","program"});
    add("component_list","Inspect available particle, cursor and audio templates.",{{"root",file}},{"root"});
    add("component_add","Append and select a native component by catalog name.",{{"root",file},{"name",file}},{"root","name"});
    add("particle_update","Edit native particle instance overrides, keeping bindings.",
        {{"id",id},{"parameters",parameters}},{"id","parameters"});
    add("audio_list","Inspect native shader, particle and script audio declarations plus numeric binding targets. "
        "No script execution. Optional id limits the search and root supplies the selected asset library.",
        {{"id",id},{"root",file}});
    const QJsonObject bandIndex{{"type","integer"},{"minimum",0},{"maximum",63}};
    const QJsonObject audioOptions{{"type",QJsonArray{"object","null"}},{"additionalProperties",false},
        {"properties",QJsonObject{
            {"bands",QJsonObject{{"type","integer"},{"enum",QJsonArray{16,32,64}}}},
            {"channel",QJsonObject{{"type","string"},{"enum",QJsonArray{"average","stereo","left","right"}}}},
            {"aggregate",QJsonObject{{"type","string"},{"enum",QJsonArray{"peak","mean"}}}},
            {"first",bandIndex},{"last",bandIndex},{"gain",between(0,100)},
            {"low",between(-10000,10000)},{"high",between(-10000,10000)}}},
        {"required",QJsonArray{"bands","channel","first","last","gain","low","high","aggregate"}}};
    add("audio_bind","Attach a native AudioBuffers response to a numeric target from audio_list. "
        "Select inclusive bands. stereo is (left+right)/2 as in native bars, average uses engine.average. Map silence to low and full scale to high. response:null removes only an intact WPE binding.",
        {{"id",id},{"path",pointer},{"response",audioOptions},{"expectedHash",file}},{"id","path","response"});
    add("particle_templates","List standalone emitter, initializer, operator and renderer presets from the chosen assets.",
        {{"root",file}},{"root"});
    const QJsonObject pSection{{"type","string"},{"enum",QJsonArray{"system","instance","children","controlpoint",
        "emitter","initializer","operator","renderer"}}};
    const QJsonObject pNode{{"type","string"},{"description","Child indexes separated by /, e.g. 0/1. Empty for root."}};
    const QJsonObject pStep{{"type","object"},{"properties",QJsonObject{
        {"op",QJsonObject{{"type","string"},{"enum",QJsonArray{"set","add","replace","move","duplicate","remove"}}}},
        {"section",pSection},{"node",pNode},{"index",index},{"to",index},{"name",file},
        {"values",QJsonObject{{"type","object"},{"additionalProperties",scalar}}}}},
        {"required",QJsonArray{"op","section"}},{"additionalProperties",false}};
    const QJsonObject pSteps{{"type","array"},{"items",pStep},{"minItems",1},{"maxItems",scene::particles::MaxSteps}};
    add("particle_get","Inspect a layer's particle system, nested references, signature and dependencies. "
                       "Optional steps preview a draft without changing the document.",
        {{"id",id},{"root",file},{"steps",pSteps}},{"id"});
    add("particle_fields","Get typed parameters for a particle section. Provide a zero-based index except for "
                          "system or instance. Use the same optional steps to query a draft.",
        {{"id",id},{"root",file},{"node",pNode},{"section",pSection},{"index",index},{"steps",pSteps}},{"id","section"});
    add("particle_edit","Apply one undoable batch to a particle layer. Use set with values, add/replace with a template "
                        "name and root, or duplicate/move/remove by index. Optionally check the signature from particle_get.",
        {{"id",id},{"root",file},{"steps",pSteps},{"expected",file}},{"id","steps"});
    add("component_follow","Toggle the editor's cursor position script on an unbound root layer.",
        {{"id",id},{"enabled",boolean}},{"id","enabled"});
    add("effect_stack","Read layer effects, zero-based passes, parameters, shader options, mask slots and particle settings.",
        {{"id",id}},{"id"});
    add("effect_update","Set effect visibility and/or parameters and shader options on one pass (default 0).",
        {{"id",id},{"index",index},{"pass",index},{"parameters",parameters},{"combos",parameters},{"visible",boolean}},{"id","index"});
    const QJsonObject step{{"type","object"},{"required",QJsonArray{"index"}},{"additionalProperties",false},
        {"properties",QJsonObject{{"index",index},{"pass",index},{"parameters",parameters},{"combos",parameters},{"visible",boolean}}}};
    add("effect_batch","Apply 1 to 256 ordered pass updates on a layer as one undo step and one live refresh.",
        {{"id",id},{"steps",QJsonObject{{"type","array"},{"minItems",1},{"maxItems",256},{"items",step}}}},{"id","steps"});
    add("effect_move","Move the effect at index to a zero-based destination.",
        {{"id",id},{"index",index},{"to",index}},{"id","index","to"});
    add("effect_remove","Remove an effect instance. Keep all assets.",{{"id",id},{"index",index}},{"id","index"});
    add("effect_audio_source","Set a supported spectrum sampler. External accepts a data image path or materials/<name>.tex, "
        "or reuses a bound texture. Internal keeps overrides. Clear removes the instance binding and returns to engine audio.",
        {{"id",id},{"index",index},{"pass",index},{"mode",QJsonObject{{"type","string"},{"enum",QJsonArray{"internal","external","clear"}}}},
         {"path",file},{"texture",file}},{"id","index","mode"});
    add("effect_mask","Assign a local image path, reuse a project mask texture or clear one declared mask slot.",
        {{"id",id},{"index",index},{"pass",index},{"slot",index},{"path",file},{"texture",file},{"clear",boolean}},
        {"id","index","slot"});
    add("mask_open","Open a layer-local mask draft. Returns size, mode, source and history state.",
        {{"id",id},{"index",index},{"pass",index},{"slot",index}},{"id","index","slot"});
    const QJsonObject coordinate{{"type","number"},{"minimum",0}};
    const QJsonObject point{{"type","object"},{"properties",QJsonObject{{"x",coordinate},{"y",coordinate}}},
                            {"required",QJsonArray{"x","y"}},{"additionalProperties",false}};
    const QJsonObject pathPoints{{"type","array"},{"minItems",1},{"maxItems",4096},{"items",point}};
    const QJsonObject fraction{{"type","number"},{"minimum",0},{"maximum",1}};
    add("mask_stroke","Paint one continuous stroke in pixels from the top left. Flow angle is clockwise from +X.",
        {{"points",pathPoints},{"erase",boolean},{"strength",fraction},{"feather",fraction},
         {"radius",QJsonObject{{"type","number"},{"minimum",.5},{"maximum",1024}}},
         {"angle",QJsonObject{{"type","number"},{"minimum",-360},{"maximum",360}}}},{"points"});
    add("mask_undo","Undo one draft stroke.");
    add("mask_redo","Redo one draft stroke.");
    add("mask_preview","Read draft pixels as PNG or hashes. Set overlay=true to see the layer underneath.",
        {{"metadataOnly",boolean},{"output",file},{"overlay",boolean}});
    add("mask_apply","Commit the mask to the target slot in one undoable edit and close the draft.");
    add("mask_cancel","Discard the draft without changing the document.");
    add("scene_open", "Open a PKG, workspace, exported project directory or project.json. A local MP4 or Video project creates a new Scene. Auto-detect metadata or specify project.",
        {{"input", file}, {"project", file}, {"discard", boolean}}, {"input"});
    add("scene_status", "Get document versions, counts, dirty state and undo/redo availability.");
    add("scene_tree", "List ordered nodes with parent/children IDs and roots.");
    add("scene_resources", "Resolve dependencies of one layer or the entire scene.", {{"id", id}});
    add("scene_controls", "Read project user controls and their defaults.");
    add("property_list", "List ordered properties with inert display labels, stored definitions and live update eligibility.");
    const QJsonObject real{{"type", "number"}};
    const QJsonObject option{{"type","object"},{"properties",QJsonObject{{"label",file},{"value",QJsonObject{{"type",QJsonArray{"string","number"}}}}}},
        {"required",QJsonArray{"label","value"}},{"additionalProperties",false}};
    const QJsonObject definition{{"type","object"},{"properties",QJsonObject{
        {"type",QJsonObject{{"type","string"},{"enum",QJsonArray{"bool","slider","color","combo","textinput","text","group"}}}},
        {"text",file},{"value",scalar},{"condition",str},{"min",real},{"max",real},{"step",real},
        {"fraction",boolean},{"precision",QJsonObject{{"type","integer"},{"minimum",0},{"maximum",8}}},
        {"options",QJsonObject{{"type","array"},{"items",option},{"minItems",1},{"maxItems",256}}}}},
        {"additionalProperties",false}};
    const QJsonObject opSpec{{"type","object"},{"properties",QJsonObject{
        {"op",QJsonObject{{"type","string"},{"enum",QJsonArray{"add","edit","move","remove"}}}},
        {"key",file},{"definition",definition},{"to",QJsonObject{{"type","integer"},{"minimum",0}}}}},
        {"required",QJsonArray{"op","key"}},{"additionalProperties",false}};
    const QJsonObject changes{{"type","array"},{"items",opSpec},{"minItems",1},{"maxItems",256}};
    const QJsonObject axis{{"type","integer"},{"minimum",0},{"maximum",3}};
    const QJsonObject frameNumber{{"type","integer"},{"minimum",0},{"maximum",scene::timeline::MaxLength}};
    const QJsonObject keyRef{{"type","object"},{"properties",QJsonObject{{"frame",frameNumber},{"channel",axis},
        {"snapshot",QJsonObject{{"type","object"},{"additionalProperties",true}}}}},
        {"required",QJsonArray{"channel","frame"}},{"additionalProperties",false}};
    const QJsonObject tangent{{"type","object"},{"properties",QJsonObject{{"enabled",boolean},{"x",between(-1,1)},{"y",real}}},
        {"required",QJsonArray{"x","y"}},{"additionalProperties",false}};
    const QJsonObject action{{"type","object"},{"properties",QJsonObject{
        {"op",QJsonObject{{"type","string"},{"enum",QJsonArray{"create","options","key","move","copy","paste","delete","link","unlink","remove"}}}},
        {"id",id},{"path",pointer},{"channel",axis},{"frame",frameNumber},{"value",real},{"name",str},
        {"parent",pointer},{"fps",QJsonObject{{"type","integer"},{"minimum",1},{"maximum",scene::timeline::MaxFps}}},
        {"length",QJsonObject{{"type","integer"},{"minimum",1},{"maximum",scene::timeline::MaxLength}}},
        {"scaleKeys",boolean},{"relative",boolean},{"startpaused",boolean},{"wraploop",boolean},
        {"mode",QJsonObject{{"type","string"},{"enum",QJsonArray{"loop","mirror","single"}}}},
        {"interpolation",QJsonObject{{"type","string"},{"enum",QJsonArray{"linear","smooth","step","custom"}}}},
        {"back",tangent},{"front",tangent},{"lockangle",boolean},{"locklength",boolean},
        {"keys",QJsonObject{{"type","array"},{"items",keyRef},{"minItems",1},{"maxItems",scene::timeline::MaxKeys}}},
        {"offset",QJsonObject{{"type","integer"},{"minimum",-scene::timeline::MaxLength},{"maximum",scene::timeline::MaxLength}}}}},
        {"required",QJsonArray{"op","id","path"}},{"additionalProperties",false}};
    const QJsonObject commands{{"type","array"},{"items",action},{"minItems",1},{"maxItems",scene::timeline::MaxSteps}};
    add("timeline_list","List native property animations, channel counts and settings. Excludes numeric skeletal clip references.",{{"id",id}});
    add("timeline_targets","List animatable numeric and vector properties including effect passes.",{{"id",id}},{"id"});
    add("timeline_get","Read the original base, animation keys and options. Optional steps inspect a draft without committing it.",
        {{"id",id},{"path",pointer},{"steps",commands}},{"id","path"});
    add("timeline_sample","Sample the data curve at a possibly fractional frame. Does not execute scripts or render native pixels.",
        {{"id",id},{"path",pointer},{"frame",between(0,scene::timeline::MaxLength*1000.)},{"steps",commands}},{"id","path","frame"});
    add("timeline_edit","Apply one undoable batch. create/options use frame length and fps. key takes channel, frame and stored value. "
        "move/copy use keys and signed offset. paste uses keys with destination channel, frame and original snapshot. delete takes keys. link uses a same-layer parent pointer. No implicit collision replacement.",
        {{"steps",commands}},{"steps"});
    add("script_list","List attached SceneScripts, source fingerprints and field paths. Does not execute scripts.",{{"id",id}});
    add("script_targets","List supported property targets, including existing script, animation and control flags.",
        {{"id",id}},{"id"});
    add("script_get","Read a script, saved value and input metadata on a supported property.",
        {{"id",id},{"path",pointer}},{"id","path"});
    add("script_watchpoints","List executable lines, local names and return sites of exported SceneScript functions without running them.",
        {{"source",file}},{"source"});
    add("script_check","Parse JavaScript locally without running it. Diagnostics, declarations and optional UTF-16 token ranges.",
        {{"source",str},{"tokens",boolean}},{"source"});
    add("script_find","Find literal text and optionally preview a replacement in supplied source. Does not edit the document.",
        {{"source",str},{"query",file},{"caseSensitive",boolean},{"wholeWord",boolean},{"replacement",str}},{"source","query"});
    add("script_templates","List neutral callbacks and optional native examples from a manually selected engine installation.",
        {{"installation",file}});
    add("script_complete","Suggest names using the installed API declarations, local symbols and optional script inputs.",
        {{"prefix",str},{"source",str},{"installation",file},{"id",id},{"path",pointer}},{"prefix"});
    add("script_edit","Attach or replace a script, edit known inputs, or detach with source:null. Optional expectedHash checks the current source. Refresh a trusted native preview separately.",
        {{"id",id},{"path",pointer},{"source",QJsonObject{{"type",QJsonArray{"string","null"}}}},
         {"inputs",QJsonObject{{"type","object"},{"additionalProperties",scalar}}},{"expectedHash",file}},{"id","path"});
    add("property_condition","Check a display condition using project values, optionally with temporary overrides. No JS runs.",
        {{"condition",str},{"values",QJsonObject{{"type","object"},{"additionalProperties",scalar}}}},{"condition"});
    add("property_plan","Preview ordered property changes without committing. The same steps work with property_design.",
        {{"steps",changes}},{"steps"});
    add("property_design","Create or change controls, groups and conditions, move by zero-based position or remove. One undo step.",
        {{"steps",changes}},{"steps"});
    add("property_targets","List supported fields on a layer, including effect values and nested script inputs.",
        {{"id",id}},{"id"});
    add("property_bind","Bind a supported target to a type-compatible control, combo choice or null. Preserve the fallback.",
        {{"id",id},{"path",pointer},{"user",user}},{"id","path","user"});
    add("property_values", "Change one or more project defaults as one undo step. Update a compatible active preview in place. Save via project_export.",
        {{"values", QJsonObject{{"type","object"},{"additionalProperties",scalar}}}}, {"values"});
    add("scene_bindings", "List user, script and animation bindings with resolution status.", {{"id", id}});
    add("scene_get", "Read the original JSON value, including any binding metadata. Omit path for full object.",
        {{"id", id}, {"path", pointer}});
    add("scene_set", "Edit a scalar or its bound default, preserving bindings. Use /origin, /visible or another pointer.",
        {{"id", id}, {"path", pointer}, {"value", scalar}}, {"path", "value"});
    add("scene_bind", "Set or clear a user control link, preserving the default and other binding fields.",
        {{"id", id}, {"path", pointer}, {"user", user}}, {"path", "user"});
    add("scene_undo", "Undo one document edit.");
    add("scene_redo", "Redo one undone document edit.");
    add("scene_save", "Save to a new PKG without overwriting. The external project.json remains separate.",
        {{"output", file}}, {"output"});
    add("project_export", "Export an independent scene project to a new directory. Optional markSaved=true establishes a clean undo point. "
                          "Use packed (default) for scene.pkg or loose for editable scene.json and assets. "
                          "Title defaults to a new scene's title or the export directory name for opened scenes. "
                          "Generate a static PNG cover unless preview is false.",
        {{"output", file}, {"title", str}, {"preview", boolean}, {"markSaved",boolean},
         {"format", QJsonObject{{"type","string"}, {"enum",QJsonArray{"packed","loose"}}}}}, {"output"});
    add("scene_close", "Close the document. Discard unsaved edits only with approval.", {{"discard", boolean}});
    const QJsonObject layer{{"type","integer"},{"minimum",0},{"description","Layer ID. Editing defaults to current selection."}};
    add("canvas_guides", "Read or update session design guides for the Qt workspace and live edit view. No document changes.",
        {{"grid",boolean},{"thirds",boolean},{"smart",boolean},{"snap",boolean},
         {"spacing",QJsonObject{{"type","integer"},{"minimum",4},{"maximum",1024}}}});
    add("canvas_align", "Preview a move and return matching guide coordinates and effective dx,dy without editing. Scale is view pixels per scene pixel.",
        {{"id",layer},{"dx",real},{"dy",real},{"scale",QJsonObject{{"type","number"},{"minimum",.001},{"maximum",64}}}},
        {"dx","dy"});
    add("canvas_hits","List unlocked candidate layers in front-to-back order, including bounds-only alternatives. Does not select.",
        {{"x",real},{"y",real},{"root",file},{"projectDefaults",boolean}},{"x","y"});
    add("canvas_select", "Select by ID or hit-test original top-left pixel x,y. Omit all to deselect.",
        {{"id",layer},{"x",real},{"y",real},{"toggle",boolean}});
    add("layer_duplicate", "Duplicate complete subtrees. Use id or the current selection. Select the new roots.",{{"id",layer}});
    add("layer_delete", "Delete selected subtrees or one by id. Retain shared assets.",{{"id",layer}});
    add("layer_group", "Group selected siblings without changing their draw order or coordinates.",{{"name",QJsonObject{{"type","string"}}}});
    add("layer_lock", "Set edit lock on the selection or id. Children inherit the parent lock.",{{"id",layer},{"locked",boolean}},{"locked"});
    add("layer_order", "Move selected subtrees or id in draw order. Front draws last.",
        {{"id",layer},{"direction",QJsonObject{{"type","string"},{"enum",QJsonArray{"up","down","front","back"}}}}},{"direction"});
    add("canvas_selection", "List selected IDs in selection order, last is primary.");
    add("canvas_nudge", "Move the selection by one scene pixel in the given direction, bypassing snap. Reload a live edit session.",
        {{"direction",QJsonObject{{"type","string"},{"enum",QJsonArray{"up","down","left","right"}}}},
         {"steps",QJsonObject{{"type","integer"},{"minimum",1},{"maximum",1000}}}},{"direction"});
    const QJsonObject shift{{"type","number"},{"minimum",-65536},{"maximum",65536}};
    add("canvas_view", "Pan content right/down by viewport pixels and/or set fit-relative zoom. No arguments resets the view. Applies to the interactive viewport or ui_preview.",
        {{"dx",shift},{"dy",shift},{"factor",QJsonObject{{"type","number"},{"minimum",.25},{"maximum",4}}}});
    add("canvas_state", "Read local transform, canvas anchor and default values of a layer or current selection.", {{"id",layer}});
    add("canvas_drag", "Move by native canvas pixels (right, down), accounting for parent transforms.",
        {{"id",layer},{"dx",real},{"dy",real}}, {"dx","dy"});
    add("canvas_transform", "Set any local x,y (Y up), scale factors or counterclockwise rotation in degrees in one undo step.",
        {{"id",layer},{"x",real},{"y",real},{"scaleX",real},{"scaleY",real},{"rotation",real}});
    add("canvas_visible", "Change local visibility.", {{"id",layer},{"visible",boolean}}, {"visible"});
    add("canvas_blend_modes","List numeric layer blend modes and localized names. Independent of material and effect parameters.");
    add("canvas_blend","Set an image or text layer blend mode, retaining the binding. Reload an active Edit preview.",
        {{"id",layer},{"mode",QJsonObject{{"type","integer"},{"minimum",0},{"maximum",scene::blend::last}}}},{"mode"});
    add("canvas_opacity", "Change local opacity from 0 to 1.",
        {{"id",layer},{"opacity",QJsonObject{{"type","number"},{"minimum",0},{"maximum",1}}}}, {"opacity"});
    add("canvas_text", "Edit the text default and keep bindings.", {{"id",layer},{"text",str}}, {"text"});
    add("media_replace","Use a new local picture, MP4 or Video descriptor for one selected image layer. Keep its ID, effects and transforms. On a puppet, use a still picture to preserve mesh, weights and motion.",
        {{"id",id},{"path",file}},{"id","path"});
    add("asset_check","Inspect references and group missing dependencies by path, including affected layers and locks. particleCheck and rigCheck report the first unsafe particle or private puppet model, material or texture link. Check a manual engine root before restoration.",
        {{"id",id},{"root",file}});
    add("asset_restore","Supply one unresolved dependency at its declared path for all referring layers. No overwrites. Use asset_check first.",
        {{"target",file},{"path",file},{"root",file}},{"target","path","root"});
    add("asset_list", "Inspect layer assets and inline scripts. Optionally specify an explicit loose assets root.",
        {{"id",id},{"root",file}});
    add("asset_extract", "Export a layer manifest and linked files to a new directory. Optional explicit loose assets root.",
        {{"id",id},{"root",file},{"output",file}}, {"id","output"});
    const auto number = [](int max) {
        return QJsonObject{{"type", "integer"}, {"minimum", 0}, {"maximum", max}};
    };
    add("tex_list", "List archive TEX entries and sizes without decoding.");
    add("tex_info", "Read a TEX header, pages and frame count without decoding.", {{"entry", file}}, {"entry"});
    QJsonObject view{{"maxEdge", number(32768)}, {"output", file}, {"metadataOnly", boolean}};
    const QString options = " maxEdge defaults to 1600 (0 = native). Return PNG inline, write a new output file,"
                            " or use metadataOnly for dimensions, RGBA SHA-256 and diagnostics.";
    view.insert("root",file);
    add("scene_projection","Inspect a read-only projected layout, resolved user defaults, camera path status and unresolved position scripts.",
        {{"root",file}});
    const QJsonObject pathAction{{"type","object"},{"properties",QJsonObject{
        {"op",QJsonObject{{"type","string"},{"enum",QJsonArray{"create","options","duplicate","remove",
                    "move","queue","key","moveKey","removeKey"}}}},
        {"index",index},{"to",index},{"name",file},{"visible",boolean},{"length",index},{"fps",index},
        {"mode",QJsonObject{{"type","string"},{"enum",QJsonArray{"single","loop"}}}},
        {"queue",QJsonObject{{"type","string"},{"enum",QJsonArray{"random","sequential"}}}},
        {"frame",index},{"x",between(-1.e7,1.e7)},{"y",between(-1.e7,1.e7)},{"zoom",between(.01,100)},
        {"interpolation",QJsonObject{{"type","string"},{"enum",QJsonArray{"linear","smooth","step"}}}}
    }},{"required",QJsonArray{"op"}},{"additionalProperties",false}};
    const QJsonObject pathSteps{{"type","array"},{"items",pathAction},{"minItems",1},{"maxItems",scene::camera::MaxEdits}};
    add("camera_path_get","Inspect a camera's external path document, queue, editability and stamp. "
        "Omit id to plan a new camera. Optional steps preview an atomic edit.",
        {{"id",id},{"root",file},{"steps",pathSteps}});
    add("camera_path_sample","Read one path's XY offsets and zoom at a frame, without executing scripts. "
        "Clip index starts at zero. May sample a draft before applying it.",
        {{"id",id},{"root",file},{"index",index},{"frame",between(0,scene::timeline::MaxLength)},{"steps",pathSteps}},
        {"index","frame"});
    add("camera_path_edit","Apply a batch as one undoable change. Omit id to create a camera. "
        "Clip index starts at zero. Use create/options for name, length in frames, fps, mode and visibility. "
        "Set key values x, y or zoom at a frame, moveKey to a new frame or removeKey. "
        "Use queue for random or sequential playback. Earlier resource bytes are retained.",
        {{"id",id},{"root",file},{"steps",pathSteps},{"expected",file},{"validateOnly",boolean}},{"steps"});
    add("camera_edit","Create a 2D camera, or edit an existing default camera by id. Set both x and y for translation. Bound fields are protected.",
        {{"id",id},{"x",real},{"y",real},{"visible",boolean},
         {"zoom",QJsonObject{{"type","number"},{"minimum",0.01},{"maximum",100}}},
         {"fov",QJsonObject{{"type","number"},{"minimum",1},{"maximum",179}}}});
    view.insert("projectDefaults",boolean);
    add("scene_preview", "Composite visible layers with static defaults. Optional root supplements missing models, materials, textures and fonts." + options, view);
    view.remove("projectDefaults");
    auto ui = view;
    ui.remove("maxEdge");
    ui.insert("layout", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"studio", "classic"}}});
    ui.insert("theme", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"dark", "light", "system"}}});
    ui.insert("width", QJsonObject{{"type", "integer"}, {"minimum", 700}, {"maximum", 2560}});
    ui.insert("height", QJsonObject{{"type", "integer"}, {"minimum", 480}, {"maximum", 1600}});
    add("ui_preview", "Render the current scene in a hidden Qt workspace. Default studio, dark, 1280x820 logical pixels. "
                      "Return PNG, save to a new file or request metadataOnly. Does not change desktop preferences.", ui);
    view.insert("frame", number(65535));
    view.insert("timeMs", number(2147483647));
    view.insert("id", id);
    add("layer_preview", "Resolve a layer to its base image before transforms; frame/timeMs select atlas/video." + options,
        view, {"id"});
    view.remove("root");
    view.remove("id");
    view.insert("entry", file);
    add("tex_preview", "Decode TEX. Use zero-based frame for an atlas, timeMs for a video." + options, view, {"entry"});
    add("cache_status", "Read document texture cache usage, hits, misses, evictions and bypasses.");
    add("cache_set", "Set the pixel cache limit in MiB (0 disables retention).", {{"limitMiB", number(2048)}}, {"limitMiB"});
    add("cache_clear", "Drop cached images and headers, retaining cumulative counters.");
    auto bounded = [](int low, int high, int fallback) {
        return QJsonObject{{"type", "integer"}, {"minimum", low}, {"maximum", high}, {"default", fallback}};
    };
    QJsonObject native{{"width", bounded(320, 1920, 640)}, {"height", bounded(180, 1080, 360)}};
    native.insert("interactive", boolean);
    QJsonArray required;
    if (!mcp) {
        native.insert("player", file);
        required.append("player");
    }
    const QString player = mcp
        ? "Requires an operator-authorized player at MCP startup (--player)."
        : "Supply the full local path to wallpaper64.exe or wallpaper32.exe in player.";
    const QJsonObject directType{{"type","string"},{"enum",QJsonArray{"video","web"}},{"default","video"}};
    add("wallpaper_open","Edit Video (default, MP4 or project.json) or explicitly type=web for a dedicated Web "
        "project folder. Web loads supported local files beside project.json. No scripts run on open. "
        "Use scene_open instead to convert a video to a Scene layer.",
        {{"input",file},{"type",directType},{"discard",boolean}},{"input"});
    add("web_new","Create an unsaved Web wallpaper with HTML, CSS and a user-property listener.",
        {{"title",file},{"discard",boolean}},{"title"});
    add("web_files","List local files, raw byte hashes, text encodings and HTML entry. Paths are project relative.");
    add("web_source","Read a UTF-8 text page. start and length use zero-based UTF-16 units after LF normalization. "
        "Advance by the returned length, which respects Unicode boundaries.",
        {{"path",file},{"start",number(project::web::MaxText)},{"length",bounded(1,project::web::MaxPage,65536)}},{"path"});
    add("web_edit","Replace a normalized UTF-16 range at start with text. Supply the raw sha256 from web_source.",
        {{"path",file},{"expectedHash",file},{"start",number(project::web::MaxText)},
         {"length",number(project::web::MaxText)},{"text",str}},{"path","expectedHash","start","length","text"});
    add("web_add","Add a new resource at project-relative path, using either text or a local file input.",
        {{"path",file},{"text",str},{"input",file}},{"path"});
    add("web_replace","Replace a local resource from input after matching sha256 from web_files.",
        {{"path",file},{"input",file},{"expectedHash",file}},{"path","input","expectedHash"});
    add("web_remove","Remove a resource matching sha256 from web_files. Check references with web_check.",
        {{"path",file},{"expectedHash",file}},{"path","expectedHash"});
    add("web_entry","Use an existing HTML resource as the Web wallpaper entry.",{{"path",file}},{"path"});
    add("web_check","Trace references from the HTML entry offline. Distinguishes missing local files, external links, "
        "runtime references, syntax issues and blocked paths. Does not execute, fetch or certify code as safe.");
    add("web_syntax","Parse a Web source buffer offline, optionally returning highlighting tokens in UTF-16 units.",
        {{"language",QJsonObject{{"type","string"},{"enum",QJsonArray{"html","css","javascript","json","text"}}}},
         {"text",str},{"tokens",boolean}},{"language","text"});
    add("wallpaper_status","Inspect the independent wallpaper, revision, video tracks, trim range and user settings.");
    add("wallpaper_update","Edit title, description, tags and/or existing property values as one undo step.",
        {{"title",file},{"description",str},{"tags",QJsonObject{{"type","array"},{"items",file},{"maxItems",128}}},
         {"values",QJsonObject{{"type","object"},{"additionalProperties",scalar}}}});
    add("wallpaper_cover","Replace the wallpaper preview with a PNG, JPG, GIF or BMP, or set remove=true.",
        {{"path",file},{"remove",boolean}});
    add("wallpaper_replace","Replace the source MP4, resetting the selected range. Keep the project-relative filename.",
        {{"path",file}},{"path"});
    add("wallpaper_trim","Cut from the original MP4, in milliseconds, exclusive out. audioTrack defaults to -2 "
        "(all), -1 mutes, 0 selects the first audio track. Full range with all tracks restores original bytes.",
        {{"inMs",number(2147483647)},{"outMs",number(2147483647)},{"audioTrack",bounded(-2,7,-2)}},{"inMs","outMs"});
    add("wallpaper_preview","Inspect a decoded frame of the result (video), source, or cover (first frame)."+options,
        {{"view",QJsonObject{{"type","string"},{"enum",QJsonArray{"video","source","cover"}}}},
         {"timeMs",number(2147483647)},{"maxEdge",number(8192)},{"output",file},{"metadataOnly",boolean}});
    add("wallpaper_undo","Undo one independent wallpaper edit.");
    add("wallpaper_redo","Redo one independent wallpaper edit.");
    add("wallpaper_save","Write a detached wallpaper to a new directory without modifying the original project.",
        {{"output",file}},{"output"});
    add("wallpaper_close","Close the independent wallpaper. Unsaved changes require discard=true.",{{"discard",boolean}});
    auto playback=native;
    playback.remove("interactive");
    playback.insert("trusted",boolean);
    QJsonArray playbackRequired{"trusted"};
    if (!mcp) playbackRequired.append("player");
    add("wallpaper_play","Preview a trusted independent wallpaper in an isolated native player window. "
        "May play audio. Web code can access the network. Requires trusted=true. Read with native_frame and close with native_stop. "+player,
        playback,playbackRequired);
    add("native_start", "Start or refresh a native preview in an already running Wallpaper Engine player on Windows. "
                        "Set interactive=true for a Qt canvas. Only use trusted local projects. This executes scene scripts and may play audio. " + player,
        native, required);
    QJsonObject spectrum{{"listen",boolean},{"samples",bounded(1,160,30)},{"intervalMs",bounded(0,500,50)},
        {"bands",QJsonObject{{"type","integer"},{"enum",QJsonArray{16,32,64}},{"default",32}}}};
    QJsonArray spectrumRequired{"listen"};
    if (!mcp) {spectrum.insert("player",file); spectrumRequired.append("player");}
    add("native_spectrum","Read left, right and average bands from Wallpaper Engine AudioBuffers in an isolated "
        "generated scene. No project needed. Requires listen=true with permission to read the player's current "
        "spectrum. Stop previews first. No audio recording, device selection or volume changes. "+player,
        spectrum,spectrumRequired);
    QJsonObject watch{{"id",id},{"path",pointer},{"event",file},{"expectedHash",file},
        {"mode",QJsonObject{{"type","string"},{"enum",QJsonArray{"entry","before","return"}}}},
        {"line",QJsonObject{{"type","integer"},{"minimum",1},{"maximum",262144}}},
        {"expressions",QJsonObject{{"type","array"},{"items",file},{"minItems",1},{"maxItems",4}}},
        {"samples",bounded(1,60,8)},{"intervalMs",bounded(0,1000,80)},{"trusted",boolean}};
    auto watchRequired=QJsonArray{"id","path","expressions","trusted"};
    if (!mcp) {watch.insert("player",file); watchRequired.append("player");}
    add("script_watch","Observe one to four dotted names or $return in a temporary instrumented native scene. "
        "Choose event (default update) and mode (default return). before requires a line from script_watchpoints. "
        "Stop active previews first. trusted=true executes scene scripts and may play audio. "+player,watch,watchRequired);
    QJsonObject seek{{"id",id},{"path",pointer},{"frame",between(0,scene::timeline::MaxLength)},
        {"steps",commands},{"stabilize",boolean},{"keepOpen",boolean},{"trusted",boolean},{"output",file},{"metadataOnly",boolean}};
    QJsonArray seekRequired{"id","path","frame","trusted"};
    if (!mcp) {seek.insert("player",file); seekRequired.append("player");}
    add("timeline_seek","Pause a selected property animation in a temporary native copy. Return the actual frame after confirmation. "
        "Optional draft steps never change the project. keepOpen allows repeated jumps in the same named window until native_stop. "
        "stabilize=true adds 0.0001 to interior integer positions. Other animations continue. Requires trusted=true. Scripts may execute and audio may play. "+player,seek,seekRequired);
    add("native_check","Check selected player and report a running sibling by name only. Never launches or changes players.",
        mcp ? QJsonObject{} : QJsonObject{{"player",file}},required);
    add("native_status", "Check if this session's native preview is active and if its scene or assets changed.");
    add("native_focus", "Request foreground focus for this session's active native preview so the user can interact "
                        "with it directly. Windows may deny focus. Check foreground in the response.");
    add("native_frame", "Capture a frame from this session's active native preview. Default timeout 10000 ms. "
                        "Return PNG inline, write a new file or use metadataOnly for frame metadata and RGBA SHA-256.",
        {{"timeoutMs", bounded(100, 30000, 10000)}, {"output", file}, {"metadataOnly", boolean}});
    add("native_mode", "Switch the interactive viewport between real player input and document editing.",
        {{"mode", QJsonObject{{"type","string"},{"enum",QJsonArray{"interact","edit"}}}}}, {"mode"});
    add("native_zoom", "Set fit-relative zoom at optional viewport pixel x,y. Omit arguments to fit.",
        {{"factor",QJsonObject{{"type","number"},{"minimum",.25},{"maximum",4}}},{"x",real},{"y",real}});
    add("native_click", "Edit: pick by original canvas x,y and optional candidate ID. Interact: read the last actual click, or wait for the next with timeoutMs. Never injects input.",
        {{"x",real},{"y",real},{"toggle",boolean},{"candidate",layer},{"timeoutMs",bounded(0,30000,0)}});
    add("native_drag", "Edit: move selected layer by canvas dx,dy and refresh. Interact: read or await a real drag.",
        {{"dx",real},{"dy",real},{"timeoutMs",bounded(0,30000,0)}});
    add("native_pick", "Probe an aligned live edit frame by scene coordinates. List candidates with source frame/project-defaults/document/none, boundsOnly and temporary dx,dy. A non-translation includes matrix [m11,m12,m21,m22,dx,dy] from saved to displayed scene. occluded counts masked probe samples. Does not select.",
        {{"x",real},{"y",real}},{"x","y"});
    add("native_transform","Set selected layer local scales and/or rotation in degrees in one live edit and reload.",
        {{"scaleX",real},{"scaleY",real},{"rotation",real}});
    add("native_refresh", "Reload the interactive preview from the current document and retain the viewport.");
    add("native_stop", "Close only this session's native preview and release its temporary project.");
    return tools;
}

bool matches(const QString &type, const QJsonValue &v)
{
    if (type == "string") return v.isString();
    if (type == "object") return v.isObject();
    if (type == "array") return v.isArray();
    if (type == "integer") return v.isDouble() && double(v.toInteger()) == v.toDouble();
    if (type == "boolean") return v.isBool();
    if (type == "number") return v.isDouble();
    if (type == "null") return v.isNull();
    return false;
}

void validate(const QJsonObject &schema, const QJsonObject &args)
{
    for (const auto &required : schema.value("required").toArray()) {
        if (!args.contains(required.toString()))
            throw Error("Missing argument: " + required.toString());
    }
    const auto properties = schema.value("properties").toObject();
    for (auto it = args.begin(); it != args.end(); ++it) {
        if (!properties.contains(it.key()) && schema.value("additionalProperties").toBool()) continue;
        const auto spec = properties.contains(it.key()) ? properties.value(it.key()).toObject()
                                                        : schema.value("additionalProperties").toObject();
        const auto type = spec.value("type");
        const auto v = it.value();
        bool valid = matches(type.toString(), v);
        for (const auto &option : type.toArray())
            valid |= matches(option.toString(), v);
        if (!valid || (v.isString() && v.toString().size() < spec.value("minLength").toInt())
            || (spec.contains("enum") && !spec.value("enum").toArray().contains(v))
            || (spec.contains("minimum") && v.toDouble() < spec.value("minimum").toDouble())
            || (spec.contains("maximum") && v.toDouble() > spec.value("maximum").toDouble()))
            throw Error("Unknown or invalid argument: " + it.key());
        if (v.isObject()) validate(spec, v.toObject());
        if (v.isArray()) {
            const auto array=v.toArray();
            const auto item=spec.value("items").toObject();
            if (array.size()<spec.value("minItems").toInt() || array.size()>spec.value("maxItems").toInt())
                throw Error("Invalid array length: "+it.key());
            for (const auto &entry : array) {
                if (!matches(item.value("type").toString(),entry)) throw Error("Invalid array item");
                validate(item,entry.toObject());
            }
        }
    }
}

QString rootDirectory(const QString &value)
{
    const QFileInfo info(value);
    if (value.isEmpty() || !info.isDir() || info.canonicalFilePath().isEmpty())
        throw Error("Expected an existing local root directory");
    return info.canonicalFilePath();
}

bool within(const QString &root, const QString &path)
{
    const QString relative = QDir(root).relativeFilePath(path);
    return !relative.isEmpty() && !QDir::isAbsolutePath(relative)
        && relative != ".." && !relative.startsWith("../");
}

QString playerFile(const QString &value)
{
    const auto local = QDir::fromNativeSeparators(value);
    const QFileInfo info(local);
    const auto name = info.fileName().toLower();
    if (local.contains(QChar::Null) || !info.isAbsolute() || local.startsWith("//")
#ifdef Q_OS_WIN
        || local.size() < 4 || local.at(1) != ':' || local.at(2) != '/' || local.mid(2).contains(':')
#endif
        || (name != "wallpaper64.exe" && name != "wallpaper32.exe"))
        throw Error("Expected a full local player path to wallpaper64.exe or wallpaper32.exe");
    pkg::checkInputFile(local);
    const auto canonical = info.canonicalFilePath();
    if (canonical.isEmpty() || QFileInfo(canonical).fileName().toLower() != name)
        throw Error("Cannot resolve player path");
    return canonical;
}
} // namespace

Tools::Tools(const QString &root, const QStringList &readRoots, const QString &player)
    : m_root(rootDirectory(root)), m_readRoots{m_root}
{
    for (const auto &value : readRoots)
        m_readRoots.append(rootDirectory(value));
    if (!player.isEmpty()) m_player = playerFile(player);
}

const QJsonArray &Tools::list() const
{
    static const QJsonArray cli = definitions(false), mcp = definitions(true);
    return m_root.isEmpty() ? cli : mcp;
}

QJsonObject Tools::stopNative()
{
    m_surface.reset();
    m_motion.reset();
    m_interactionError.clear();
    auto result = m_native.stop();
    m_wallpaperPlaying=false;
    return result;
}

QString Tools::path(const QString &value, bool output) const
{
    if (value.contains(QChar::Null))
        throw Error("Invalid file path");
    if (m_root.isEmpty())
        return value;
    const auto local = QDir::fromNativeSeparators(value);
#ifdef Q_OS_WIN
    if (local.startsWith("//") || local.mid(2).contains(':') ||
        (local.size() > 1 && local[1] == ':' && !local.mid(2).startsWith('/')))
        throw Error("Use a local path without alternate streams");
#endif
    const auto absolute = QDir::cleanPath(QDir(m_root).absoluteFilePath(local));
    const QFileInfo info(absolute);
    const auto checked = output ? info.absolutePath() : absolute;
    const auto allowed = output ? QStringList{m_root} : m_readRoots;
    for (const auto &root : allowed) {
        if (within(root, checked)) {
            const auto canonical = QFileInfo(checked).canonicalFilePath();
            if (!canonical.isEmpty() && within(root, canonical))
                return absolute;
        }
    }
    throw Error("Path outside permitted roots or missing input/parent");
}

QJsonObject Tools::call(const QString &name, const QJsonObject &args)
{
    QJsonObject schema;
    for (const auto &item : list()) {
        const auto spec = item.toObject();
        if (spec.value("name") == name) {
            schema = spec.value("inputSchema").toObject();
            break;
        }
    }
    if (schema.isEmpty())
        throw Error("Unknown tool: " + name);
    validate(schema, args);
    if (m_surface && name != "native_stop") pump();
    pollRecovery();

    const auto input = [&] { return path(args.value("input").toString()); };
    const auto output = [&] { return path(args.value("output").toString(), true); };
    const bool discard = args.value("discard").toBool();
    const auto key=args.value("key").toString();
    const auto recType=args.value("type").toString("scene");
    auto &store=recType=="video" ? m_videoRecovery : recType=="web" ? m_webRecovery : m_recovery;
    if (name=="canvas_blend_modes") return {{"modes",scene::blend::catalog()}};
    if (name=="recovery_configure") {
        // Validate the output parent, even when a read-only source root
        // happens to contain a state directory created by a different tool.
        const auto local=args.value("directory").toString();
        const auto state=path(QDir(local).filePath(scene::Recovery::folder(store.kind())),true);
        store.configure(QFileInfo(state).absolutePath(),args.value("intervalSeconds").toInt());
        return store.status();
    }
    if (name=="recovery_status") return store.status();
    if (name=="recovery_list") return {{"checkpoints",store.list()}};
    if (name=="recovery_save") {
        if (m_mask && store.kind()==scene::Recovery::Kind::Scene) throw Error("Apply or cancel the mask draft first");
        return store.save();
    }
    if (name=="recovery_check" && store.kind()!=scene::Recovery::Kind::Scene) {
        if (args.contains("root")) throw Error("Only scene recovery accepts an engine asset root");
        return project::Wallpaper::verify(store,key);
    }
    if (name=="recovery_check")
        return store.verify(key,args.contains("root") ? path(args.value("root").toString()) : QString());
    if (name=="recovery_remove") {
        if (!args.value("confirm").toBool()) throw Error("Confirm removal of this checkpoint");
        store.remove(key);
        return {{"removed",true}};
    }
    if (name=="recent_list") return {{"projects",store.recent()}};
    if (name=="recent_forget") {
        store.forget(key);
        return {{"forgotten",true}};
    }
    if (name=="script_watchpoints") return scene::script::watchpoints(args.value("source").toString());
    if (name=="script_check") return scene::script::check(args.value("source").toString(),args.value("tokens").toBool());
    if (name=="script_find") return scene::script::find(args.value("source").toString(),args.value("query").toString(),
        args.value("caseSensitive").toBool() ? Qt::CaseSensitive : Qt::CaseInsensitive,
        args.value("wholeWord").toBool(),args.value("replacement"));
    if (name=="script_templates" || name=="script_complete") {
        const auto installation=args.contains("installation") ? path(args.value("installation").toString()) : QString();
        if (name=="script_templates") return {{"templates",scene::script::templates(installation)}};
        const auto prefix=args.value("prefix").toString();
        QJsonObject inputs;
        if (args.contains("id") || args.contains("path")) {
            if (!m_doc || !args.contains("id") || !args.contains("path")) throw Error("Open a scene and supply id and path");
            const auto layer=m_doc->get(args.value("id").toInteger(),"").toObject();
            inputs=scene::script::describe(layer,args.value("path").toString()).value("scriptproperties").toObject();
        }
        if (m_doc && prefix.startsWith("engine.userProperties.")) inputs=m_doc->controls();
        const auto locals=scene::script::check(args.value("source").toString()).value("symbols").toArray();
        return scene::script::Symbols(installation).complete(prefix,inputs,locals);
    }
    if (name == "canvas_guides") {
        m_guides.grid = args.value("grid").toBool(m_guides.grid);
        m_guides.thirds = args.value("thirds").toBool(m_guides.thirds);
        m_guides.smart = args.value("smart").toBool(m_guides.smart);
        m_guides.snap = args.value("snap").toBool(m_guides.snap);
        m_guides.spacing = args.value("spacing").toInt(m_guides.spacing);
        if (m_surface) {
            m_surface->guides.options = m_guides;
            m_surface->update();
        }
        return m_guides.json();
    }
    if (name == "native_status") {
        auto result = m_native.status();
        // Two imports can have identical JSON but different pixels. Both the
        // scene and the undoable asset version must match the live snapshot.
        result.insert("stale", result.value("active").toBool() && !m_wallpaperPlaying && stale());
        if (m_surface) result.insert("viewport", m_surface->state());
        if (!m_interactionError.isEmpty()) result.insert("interactionError",m_interactionError);
        return result;
    }
    if (name == "native_stop") return stopNative();
    const auto previewPath=[&] {
        if (args.value("metadataOnly").toBool() && args.contains("output")) throw Error("Choose output or metadataOnly");
        return args.contains("output") ? output() : QString();
    };
    const auto deliver=[&](const Preview &preview,const QString &dest) {
        const bool metadata=args.value("metadataOnly").toBool();
        auto result = preview.meta;
        const auto &image = preview.pixels;
        if (image.isNull() || image.depth()!=32) throw Error("Invalid preview image");
        QCryptographicHash digest(QCryptographicHash::Sha256);
        for (int y = 0; y < image.height(); ++y)
            digest.addData(QByteArrayView(reinterpret_cast<const char *>(image.constScanLine(y)), image.width() * 4));
        result.insert("renderWidth", image.width());
        result.insert("renderHeight", image.height());
        result.insert("rgbaSha256", QString::fromLatin1(digest.result().toHex()));
        if (!dest.isEmpty()) {
            pkg::writeNewFile(dest, preview.png());
            result.insert("output", args.value("output"));
        } else if (!metadata) {
            result.insert("pngBase64", QString::fromLatin1(preview.png().toBase64()));
        }
        return result;
    };
    if (name=="native_frame") {
        const auto dest=previewPath();
        const auto preview=m_native.frame(args.value("timeoutMs").toInt(10000));
        if (preview.pixels.isNull()) throw Error("No frame from native preview");
        if (m_surface) m_surface->present(preview);
        return deliver(preview,dest);
    }
    if (m_wallpaperPlaying && name!="wallpaper_status" && name!="wallpaper_preview" &&
        (name.startsWith("wallpaper_") || (name.startsWith("native_") && name!="native_check") ||
         name=="script_watch" || name=="timeline_seek" || name=="scene_open" || name=="scene_new" ||
         name=="scene_close" || name=="recovery_restore" || name=="recent_open"))
        throw Error("Use native_stop before changing a playing wallpaper or switching sessions");
    if ((name=="wallpaper_play" || name == "native_start" || name=="native_check" || name=="script_watch" || name=="timeline_seek" || name=="native_spectrum") && !m_root.isEmpty() && m_player.isEmpty())
        throw Error("Native playback disabled. The server operator must authorize a player with mcp --player <exe>.");
    if (name=="web_syntax")
        return project::web::analyze(args.value("language").toString(),args.value("text").toString(),
                                     args.value("tokens").toBool());
    if (m_wallpaperPlaying && name.startsWith("web_") && name!="web_files" && name!="web_source" && name!="web_check")
        throw Error("Use native_stop before changing a playing Web wallpaper");
    const bool independentOpen=store.kind()!=scene::Recovery::Kind::Scene &&
            (name=="recent_open" || name=="recovery_restore");
    if (name=="wallpaper_open" || name=="wallpaper_close" || name=="web_new" || independentOpen) {
        if (m_wallpaper && m_wallpaper->dirty() && !discard)
            throw Error("Unsaved wallpaper changes. Save first or explicitly discard.");
        if (name=="wallpaper_close") {
            if (m_wallpaper) directRecovery(*m_wallpaper).finish(true);
            m_wallpaper.reset();
            return {{"closed",true}};
        }
        QString source;
        std::unique_ptr<project::Wallpaper> next;
        if (name=="web_new")
            next=std::make_unique<project::Wallpaper>(project::Wallpaper::NewWeb{args.value("title").toString()});
        else if (name=="recovery_restore") next=project::Wallpaper::restore(store,key);
        else {
            source=name=="recent_open" ? store.recentPath(key) : input();
            next=std::make_unique<project::Wallpaper>(source,args.value("type").toString("video"));
        }
        // Do not detach the current session until the new document has
        // passed all of its checks. Preserve a selected automatic checkpoint.
        if (m_wallpaper) directRecovery(*m_wallpaper).finish(name!="recovery_restore");
        next->attach(directRecovery(*next),source);
        m_wallpaper=std::move(next);
        return m_wallpaper->status();
    }
    if (name.startsWith("web_")) {
        if (!m_wallpaper || !m_wallpaper->isWeb()) throw Error("Open a Web wallpaper first");
        auto &doc=*m_wallpaper;
        const auto asset=args.value("path").toString();
        const auto expected=args.value("expectedHash").toString();
        const int start=args.value("start").toInt();
        if (name=="web_files") return doc.webFiles();
        if (name=="web_check") return doc.webCheck();
        if (name=="web_source") return doc.webPage(asset,start,args.value("length").toInt(65536));
        if (name=="web_edit")
            doc.editWeb(asset,expected,start,args.value("length").toInt(),args.value("text").toString());
        else if (name=="web_remove") doc.removeWeb(asset,expected);
        else if (name=="web_entry") doc.setEntry(asset);
        else if (name=="web_add" || name=="web_replace") {
            if (args.contains("input")==args.contains("text")) throw Error("Choose either input or text");
            const auto data=args.contains("input") ? project::web::importFile(input()) :
                                                    project::web::newText(asset,args.value("text").toString());
            doc.addWeb(asset,data,expected);
        } else throw Error("Unsupported Web command");
        return doc.status();
    }
    if (name.startsWith("wallpaper_")) {
        if (!m_wallpaper) throw Error("Open an independent wallpaper first");
        auto &doc=*m_wallpaper;
        if (name=="wallpaper_update") doc.update(args);
        else if (name=="wallpaper_cover") {
            if (args.contains("path")==args.value("remove").toBool()) throw Error("Choose a path or remove=true");
            if (args.contains("path")) doc.replaceCover(path(args.value("path").toString()));
            else doc.removeCover();
        } else if (name=="wallpaper_replace") doc.replaceVideo(path(args.value("path").toString()));
        else if (name=="wallpaper_trim")
            doc.trim({args.value("inMs").toInt(),args.value("outMs").toInt(),args.value("audioTrack").toInt(-2)});
        else if (name=="wallpaper_undo") doc.undo();
        else if (name=="wallpaper_redo") doc.redo();
        else if (name=="wallpaper_save") {
            auto result=doc.saveAs(output());
            directRecovery(doc).noteSaved(QDir(output()).filePath("project.json"));
            result.insert("output",args.value("output"));
            return result;
        } else if (name=="wallpaper_play") {
            if (!args.value("trusted").toBool()) throw Error("Only play explicitly trusted wallpaper projects");
            if (m_surface || m_mask) throw Error("Finish interactive playback or masking first");
            const auto player=playerFile(m_root.isEmpty() ? args.value("player").toString() : m_player);
            const QSize size(args.value("width").toInt(640),args.value("height").toInt(360));
            const auto result=m_native.startWallpaper(doc,player,size,m_root);
            m_wallpaperPlaying=true;
            return result;
        } else if (name=="wallpaper_preview") {
            const auto dest=previewPath();
            const auto view=args.value("view").toString("video");
            const auto time=args.value("timeMs").toInt();
            const auto edge=args.value("maxEdge").toInt(1600);
            if (view=="cover" && args.contains("timeMs")) throw Error("Cover preview only supports the first frame");
            int seek=0;
            auto image=view=="cover" ? doc.cover() : doc.frame(time,view=="source",&seek);
            QJsonObject meta{{"view",view},{"width",image.width()},{"height",image.height()}};
            if (view!="cover") {
                meta.insert("timeMs",time);
                meta.insert("seekMs",seek);
            }
            if (edge && qMax(image.width(),image.height())>edge)
                image=image.scaled(edge,edge,Qt::KeepAspectRatio,Qt::SmoothTransformation);
            if (image.isNull()) throw Error("Unable to scale wallpaper preview");
            return deliver({image.convertToFormat(QImage::Format_RGBA8888),meta},dest);
        } else if (name!="wallpaper_status") throw Error("Unsupported wallpaper command");
        return doc.status();
    }
    if (name=="native_spectrum") {
        if (!args.value("listen").toBool()) throw Error("Explicit listen=true required to read the native spectrum");
        if (m_surface) throw Error("Stop the interactive preview first");
        return m_native.spectrum(playerFile(m_root.isEmpty() ? args.value("player").toString() : m_player),args,m_root);
    }
    if (name=="native_check")
        return NativePreview::checkPlayer(playerFile(m_root.isEmpty()?args.value("player").toString():m_player));
    if (name.startsWith("pkg_")) {
        const auto file = input();
        if (name == "pkg_pack") {
            pkg::pack(file, output());
        } else {
            pkg::checkInputFile(file);
            pkg::Archive archive(file);
            if (name == "pkg_list") {
                QJsonArray entries;
                for (const auto &e : archive.entries())
                    entries.append(QJsonObject{{"path", e.path}, {"offset", qint64(e.offset)}, {"size", qint64(e.size)}});
                return {{"entries", entries}, {"version", archive.version()}, {"dataStart", archive.dataStart()}};
            }
            if (name == "pkg_extract")
                archive.extract(args.value("entry").toString(), output());
            else
                archive.unpack(output());
        }
        return {{"output", args.value("output")}};
    }
    if (name == "particle_templates")
        return {{"templates",scene::particles::templates(path(args.value("root").toString()))}};
    if (name == "component_list")
        return {{"components",scene::componentList(path(args.value("root").toString()))}};
    if (name == "effect_list")
        return {{"effects", scene::effectTemplates(path(args.value("root").toString()))}};
    if (name == "scene_close" || name == "scene_open" || name == "scene_new" ||
        name=="recovery_restore" || name=="recent_open") {
        if (m_mask && !discard) throw Error("Apply or cancel the mask draft first");
        if (m_doc && m_doc->dirty() && !discard)
            throw Error("Unsaved changes. Save first or explicitly discard.");
        if (name == "scene_close") {
            stopNative();
            clearPickingLayout();
            m_renderer.reset();
            m_mask.reset();
            m_recovery.finish(true);
            m_doc.reset();
            m_selected.reset();
            return {{"closed", true}};
        }
        QString filename,source,project;
        QJsonObject conversion;
        std::unique_ptr<scene::Document> document;
        if (name == "scene_new") {
            filename = args.value("title").toString().trimmed();
            document = std::make_unique<scene::Document>(args.value("title").toString(),
                args.value("width").toInt(), args.value("height").toInt(), args.value("background").toString());
        } else if (name=="recovery_restore") {
            document=m_recovery.restore(key,&filename);
        } else {
            if (name=="recent_open") {
                const auto item=m_recovery.recentProject(key);
                source=item.value("path").toString();
                project=item.value("project").toString();
            } else {
                if (args.contains("project")) project=path(args.value("project").toString());
                source=input();
            }
            filename = QFileInfo(source).fileName();
            auto opened=openEditable(source,project);
            document=std::move(opened.document);
            conversion=opened.conversion;
            if (!conversion.isEmpty()) filename=conversion.value("name").toString();
        }
        auto renderer = std::make_unique<Renderer>(*document);
        stopNative();
        if (name=="recovery_restore") m_recovery.finish(); // keep the selected copy until explicitly removed
        m_recovery.attach(*document,filename,source,project);
        m_filename = filename;
        clearPickingLayout();
        m_renderer = std::move(renderer);
        m_mask.reset();
        m_doc = std::move(document);
        select(conversion.isEmpty() ? scene::ObjectId{} : scene::ObjectId(conversion.value("id").toInteger()));
        m_zoom=1; m_pan={};
        auto result=m_doc->status();
        if (!conversion.isEmpty()) result.insert("videoLayer",conversion);
        return result;
    }
    if (!m_doc)
        throw Error("Open or create a scene first");
    if (name=="script_watch") {
        if (!args.value("trusted").toBool()) throw Error("Only sample explicitly trusted scenes");
        if (m_mask) throw Error("Finish the mask draft first");
        if (m_surface) throw Error("Stop the interactive preview before debugging");
        const auto player=playerFile(m_root.isEmpty() ? args.value("player").toString() : m_player);
        return m_native.watch(*m_doc,player,args,m_root);
    }
    if (name == "native_focus") return m_native.focus();
    if (name == "native_start") {
        const auto player = playerFile(m_root.isEmpty() ? args.value("player").toString() : m_player);
        const QSize size(args.value("width").toInt(640), args.value("height").toInt(360));
        stopNative();
        if (args.value("interactive").toBool()) {
            m_activePlayer = player;
            m_initialSize = size;
            return refresh();
        }
        auto result = m_native.start(*m_doc, player, size, m_root);
        return result;
    }
    if (name.startsWith("native_")) return interact(name,args);
    if (name == "project_export") {
        auto result = m_renderer->exportProject(output(), args.value("format").toString("packed"),
                                                 args.value("title").toString(), args.value("preview").toBool(true));
        result.insert("output", args.value("output"));
        if (args.value("markSaved").toBool()) m_doc->markProjectSaved();
        m_recovery.noteSaved(QDir(output()).filePath("project.json"));
        return result;
    }
    if (name=="timeline_edit") {
        if (m_mask) throw Error("Finish the mask draft first");
        if (m_surface && (!m_surface->editing() || stale())) throw Error("Enter a current live edit view first");
        const bool live=m_native.current(*m_doc);
        const bool changed=m_doc->editTimeline(args.value("steps").toArray());
        auto out=m_doc->status();
        out.insert("changed",changed);
        if (changed && live) out.insert("preview","reload-required");
        return out;
    }
    if (name=="timeline_list" || name=="timeline_targets" || name=="timeline_get" || name=="timeline_sample") {
        scene::timeline::Draft draft(m_doc->get({},"").toObject());
        const auto id=args.value("id").toInteger();
        if (name=="timeline_list") return draft.list(args.contains("id") ? scene::ObjectId(id) : scene::ObjectId{});
        if (name=="timeline_targets") return {{"id",id},{"locked",m_doc->locked(id)},{"targets",draft.targets(id)}};
        if (args.contains("steps")) draft.apply(args.value("steps").toArray());
        auto desc=draft.describe({id,args.value("path").toString()});
        desc.insert("locked",m_doc->locked(id));
        if (name=="timeline_get") return desc;
        return scene::timeline::sample(desc,args.value("frame").toDouble());
    }
    if (name=="audio_list") {
        const auto root=args.contains("root") ? path(args.value("root").toString()) : QString();
        return scene::audio::inspect(*m_doc,args.contains("id") ? scene::ObjectId(args.value("id").toInteger()) : scene::ObjectId{},root);
    }
    if (name=="script_list") {
        scene::ObjectId id;
        if (args.contains("id")) id=args.value("id").toInteger();
        return scene::script::list(m_doc->get({},"").toObject(),id);
    }
    if (name=="script_targets" || name=="script_get" || name=="script_edit" || name=="audio_bind") {
        const auto id=args.value("id").toInteger();
        const auto pointer=args.value("path").toString();
        const auto layer=m_doc->get(id,"").toObject();
        if (name=="script_targets")
            return {{"id",id},{"locked",m_doc->locked(id)},{"targets",scene::script::targets(layer)}};
        if (name=="script_get") return scene::script::describe(layer,pointer);
        if (name=="script_edit" && !args.contains("source") && args.value("inputs").toObject().isEmpty())
            throw Error("Supply script source, null, or input changes");
        if (m_mask) throw Error("Finish the mask draft first");
        if (m_surface && (!m_surface->editing() || stale())) throw Error("Enter a current live edit view first");
        const bool live=m_native.current(*m_doc);
        if (name=="audio_bind")
            scene::audio::bind(*m_doc,id,pointer,args.value("response"),args.value("expectedHash").toString());
        else m_doc->editScript(id,pointer,args.value("source"),args.value("inputs").toObject(),args.value("expectedHash").toString());
        const bool changed=layer!=m_doc->get(id,"");
        auto out=m_doc->status();
        out.insert("changed",changed);
        if (changed && live) out.insert("preview","reload-required");
        return out;
    }
    if (name=="property_list") return scene::controlIndex(m_doc->controls());
    if (name=="property_condition") {
        const auto values=args.value("values").toObject();
        auto controls=m_doc->controls();
        if (!values.isEmpty()) controls=scene::changedControls(controls,values);
        return scene::displayCondition(controls,args.value("condition").toString());
    }
    if (name=="property_plan") return scene::controlIndex(scene::authorControls(m_doc->controls(),
        args.value("steps").toArray(),m_doc->get({},"").toObject()));
    if (name=="property_targets" || name=="property_bind") {
        const auto layer=args.value("id").toInteger();
        if (name=="property_targets")
            return {{"id",layer},{"locked",m_doc->locked(layer)},{"targets",scene::propertyTargets(m_doc->get(layer,"").toObject())}};
        if (m_mask) throw Error("Finish the mask draft first");
        const bool live=m_native.current(*m_doc);
        if (m_surface && (!m_surface->editing() || !live)) throw Error("Enter a current live edit view first");
        const auto before=m_doc->get(layer,"");
        m_doc->bindProperty(layer,args.value("path").toString(),args.value("user"));
        auto result=m_doc->status();
        const bool changed=before!=m_doc->get(layer,"");
        result.insert("changed",changed);
        if (changed && live) {
            result.insert("preview","reload-required");
            if (m_surface) try { refresh(); result.insert("preview","reloaded"); }
            catch (const Error &e) { result.insert("previewError",QString::fromUtf8(e.what())); }
        }
        return result;
    }
    const bool propertyUndo=name=="scene_undo" && m_doc->status().value("undoProperties").toBool();
    const bool propertyRedo=name=="scene_redo" && m_doc->status().value("redoProperties").toBool();
    if (name=="property_values" || name=="property_design" || propertyUndo || propertyRedo) {
        if (m_mask) throw Error("Finish the mask draft first");
        const bool live=m_native.current(*m_doc);
        if (m_surface && (!m_surface->editing() || !live)) throw Error("Enter a current live edit view first");
        const auto before=m_doc->controls();
        if (propertyUndo) m_doc->undo();
        else if (propertyRedo) m_doc->redo();
        else if (name=="property_design") m_doc->editControls(args.value("steps").toArray());
        else m_doc->setControlValues(args.value("values").toObject());
        auto result=m_doc->status();
        const bool changed=before!=m_doc->controls();
        if (!propertyUndo && !propertyRedo) result.insert("changed",changed);
        if (live && changed) {
            try {
                if (m_native.syncValues(*m_doc)) result.insert("preview","dispatched");
                else if (m_surface) { refresh(); result.insert("preview","reloaded"); }
                else result.insert("preview","reload-required");
            } catch (const Error &e) {
                // The document edit already succeeded. Never report that a
                // failed player update also rolled back the user's values.
                result.insert("preview","reload-required");
                result.insert("previewError",QString::fromUtf8(e.what()));
            }
        }
        return result;
    }
    scene::ObjectId id;
    if (args.contains("id"))
        id = args.value("id").toInteger();
    if (name=="camera_path_get" || name=="camera_path_sample" ||
        (name=="camera_path_edit" && args.value("validateOnly").toBool())) {
        const auto root=args.contains("root") ? path(args.value("root").toString()) : QString();
        const auto steps=args.value("steps").toArray();
        if (name=="camera_path_edit")
            return scene::camera::edit(*m_doc,id,root,steps,args.value("expected").toString(),true);
        auto draft=scene::camera::open(*m_doc,id,root);
        if (!steps.isEmpty()) draft=scene::camera::apply(draft,steps);
        if (name=="camera_path_get") return draft;
        return scene::camera::sample(draft,args.value("index").toInt(-1),args.value("frame").toDouble());
    }
    if (name=="rig_source") return scene::rig::Source::open(*m_doc,*id).info();
    if (name=="rig_create" && args.value("validateOnly").toBool())
        return scene::rig::create(*m_doc,*id,args.value("recipe").toObject(),args.value("steps").toArray(),
                                  args.value("expected").toString(),true);
    if (name=="rig_list" || name=="rig_get" || name=="rig_pose" || name=="rig_mesh" ||
        (name=="rig_edit" && args.value("validateOnly").toBool())) {
        const auto root=args.contains("root") ? path(args.value("root").toString()) : m_renderer->assetRoot;
        if (name=="rig_list") return scene::rig::list(*m_doc,root);
        const auto steps=args.value("steps").toArray();
        if (name=="rig_edit")
            return scene::rig::edit(*m_doc,*id,root,steps,args.value("expected").toString(),true);
        auto draft=args.contains("recipe")
            ? scene::rig::Source::open(*m_doc,*id).build(args.value("recipe").toObject())
            : scene::rig::Draft::open(*m_doc,*id,root);
        if (!steps.isEmpty()) draft.apply(steps);
        const int clip=args.value("clip").toInt(-1), frame=args.value("frame").toInt();
        if (name=="rig_pose") return draft.pose(clip,frame);
        if (name=="rig_mesh") return draft.mesh(args.value("start").toInt(),args.value("limit").toInt(256),
                                                args.value("triangleStart").toInt(),clip,frame);
        return draft.info();
    }
    if (name=="particle_get" || name=="particle_fields") {
        const auto root=args.contains("root") ? path(args.value("root").toString()) : QString();
        auto state=scene::particles::inspect(*m_doc,*id,root);
        if (args.contains("steps")) state=scene::particles::preview(state,args.value("steps").toArray());
        if (name=="particle_fields") return scene::particles::fields(state,args.value("node").toString(),
            args.value("section").toString(),args.value("index").toInt(-1));
        return state;
    }
    if (name.startsWith("layer_") && name!="layer_preview") {
        if (m_surface && (!m_surface->editing() || stale())) throw Error("Enter a current live edit view first");
        auto op=name.mid(6);
        if (op=="order") op=args.value("direction").toString();
        if (op=="lock" && !args.value("locked").toBool()) op="unlock";
        const auto revision=m_doc->revision();
        m_group=m_doc->arrange(id ? QList<qint64>{*id} : selection(),op,args.value("name").toString());
        m_selected=m_group.isEmpty() ? scene::ObjectId{} : scene::ObjectId(m_group.last());
        const bool changed=revision!=m_doc->revision();
        if (m_surface) {
            if (changed) refresh();
            else outline();
        }
        QJsonArray ids;
        for (auto member : m_group) ids.append(member);
        return {{"ids",ids},{"changed",changed}};
    }
    if (name=="mask_open") {
        if (m_mask) throw Error("Apply or cancel the current mask draft first");
        m_mask=std::make_unique<MaskDraft>(*m_doc,*m_renderer,args);
        return m_mask->status();
    }
    if (name.startsWith("mask_") && !m_mask) throw Error("Open a mask draft first");
    if (name=="mask_cancel") {
        m_mask.reset();
        return {{"cancelled",true}};
    }
    if (name=="mask_undo" || name=="mask_redo") {
        m_mask->step(name=="mask_redo");
        return m_mask->status();
    }
    if (name=="mask_stroke") {
        MaskBrush brush;
        brush.radius=args.value("radius").toDouble(brush.radius);
        brush.strength=args.value("strength").toDouble(brush.strength);
        brush.feather=args.value("feather").toDouble(brush.feather);
        brush.angle=args.value("angle").toDouble();
        brush.erase=args.value("erase").toBool();
        if (!m_mask->flow() && args.contains("angle")) throw Error("Angle requires a flow mask");
        QList<QPointF> points;
        for (const auto &v : args.value("points").toArray()) {
            const auto p=v.toObject();
            points.append({p.value("x").toDouble(),p.value("y").toDouble()});
        }
        m_mask->stroke(brush,points);
        return m_mask->status();
    }
    if (name=="scene_projection")
        return projectDefaults(*m_doc,args.contains("root") ? path(args.value("root").toString()) : QString()).report;
    if (name=="effect_program") return scene::program::inspect(*m_doc,*id,args.value("index").toInt(-1));
    if (name=="effect_build" && args.value("validateOnly").toBool())
        return scene::program::build(*m_doc,*id,args.value("program").toObject(),args.value("index").toInt(-1),
                                     args.value("expected").toString(),true);
    if (name=="effect_stack") return m_renderer->effectStack(*id);
    if (name=="font_check") return scene::checkFonts(*m_doc,args.contains("root") ? path(args.value("root").toString()) : QString(),id);
    if (name=="font_list") return scene::fontList(*m_doc,args.contains("root") ? path(args.value("root").toString()) : QString());
    const bool design=name=="text_create" || name=="text_style" || name=="solid_create" ||
                      name=="compose_create" || name=="surface_style";
    const bool component=design || name=="asset_restore" || name=="media_replace" ||
                         name=="video_import" || name=="camera_path_edit" || name=="camera_edit" || name=="mask_apply" || name.startsWith("effect_") || name=="particle_update" ||
                         name=="particle_edit" || name=="rig_edit" || name=="rig_create" || name.startsWith("component_");
    if (component && m_surface && (!m_surface->editing() || stale()))
        throw Error("Enter a current live edit view first");
    if (name == "image_import" || component || name == "scene_undo" || name == "scene_redo") {
        const auto revision = m_doc->revision();
        const auto assets=m_doc->assetVersion();
        const auto budget = m_renderer->textures.status().value("limitBytes").toInteger() / (1024 * 1024);
        QJsonObject result;
        if (name=="effect_build") {
            if (m_mask) throw Error("Finish the mask draft first");
            if (m_surface && !args.value("trusted").toBool()) throw Error("Only preview trusted shader code");
            result=scene::program::build(*m_doc,*id,args.value("program").toObject(),
                                         args.value("index").toInt(-1),args.value("expected").toString());
            select(id);
        } else if (name=="rig_create") {
            if (m_mask) throw Error("Finish the mask draft first");
            result=scene::rig::create(*m_doc,*id,args.value("recipe").toObject(),args.value("steps").toArray(),
                                      args.value("expected").toString());
            select(id);
        } else if (name=="rig_edit") {
            if (m_mask) throw Error("Finish the mask draft first");
            const auto root=args.contains("root") ? path(args.value("root").toString()) : m_renderer->assetRoot;
            result=scene::rig::edit(*m_doc,*id,root,args.value("steps").toArray(),args.value("expected").toString());
            select(id);
        } else if (name=="particle_edit") {
            if (m_mask) throw Error("Finish the mask draft first");
            const auto root=args.contains("root") ? path(args.value("root").toString()) : QString();
            result=scene::particles::edit(*m_doc,*id,root,args.value("steps").toArray(),args.value("expected").toString());
            select(id);
        } else if (name=="media_replace" || name=="asset_restore") {
            if (m_mask) throw Error("Finish the mask draft first");
            const auto source=path(args.value("path").toString());
            if (name=="media_replace") {
                result=replaceMedia(*m_doc,*id,source);
                select(id);
            } else result=restoreAsset(*m_doc,path(args.value("root").toString()),args.value("target").toString(),source);
        } else if (design) {
            if (m_mask) throw Error("Finish the mask draft first");
            auto options=args;
            if (options.contains("font") && options.contains("fontPath"))
                throw Error("Choose a font or import a file, not both");
            for (const auto key : {"root","fontPath"})
                if (options.contains(key)) options.insert(key,path(options.value(key).toString()));
            auto kind=name.section('_',0,0);
            if (name=="surface_style")
                kind=plain(m_doc->get(id,"/image"))=="models/util/solidlayer.json" ? "solid" : "compose";
            result=scene::designLayer(*m_doc,kind,id,options);
            select(result.value("id").toInteger());
        } else if (name=="mask_apply") {
            result=m_mask->status();
            result.insert("changed",m_mask->apply(*m_doc));
            m_mask.reset();
        } else if (name=="video_import") {
            if (m_mask) throw Error("Finish the mask draft first");
            result=VideoInput::read(path(args.value("path").toString())).insert(*m_doc,args.value("name").toString());
            select(result.value("id").toInteger());
        } else if (name=="camera_path_edit") {
            if (m_mask) throw Error("Finish the mask draft first");
            const auto root=args.contains("root") ? path(args.value("root").toString()) : QString();
            result=scene::camera::edit(*m_doc,id,root,args.value("steps").toArray(),args.value("expected").toString());
            select(result.value("id").toInteger());
        } else if (name=="camera_edit") {
            if (m_mask) throw Error("Finish the mask draft first");
            result=editCamera(*m_doc,args);
            select(result.value("id").toInteger());
        } else if (name == "image_import") {
            result = scene::importImage(*m_doc, path(args.value("path").toString()), args.value("name").toString());
            select(result.value("id").toInteger());
        } else if (name == "effect_add") {
            result = scene::addEffect(*m_doc, *id, path(args.value("root").toString()),
                                      args.value("name").toString(), args.value("parameters").toObject());
            select(id);
        } else {
            if (name=="component_add") {
                result=scene::addComponent(*m_doc,path(args.value("root").toString()),args.value("name").toString());
                select(result.value("id").toInteger());
            } else if (component) {
                if (name=="effect_batch") scene::editEffects(*m_doc,*id,args.value("steps").toArray());
                else if (name=="particle_update") scene::updateParticle(*m_doc,*id,args.value("parameters").toObject());
                else if (name=="component_follow") scene::followCursor(*m_doc,*id,args.value("enabled").toBool());
                else {
                    auto options=args;
                    if (options.contains("path")) options.insert("path",path(args.value("path").toString()));
                    scene::editEffect(*m_doc,*id,name,options);
                }
                result={{"id",*id},{"changed",m_doc->revision()!=revision}};
            } else {
                if (name == "scene_undo") m_doc->undo();
                else m_doc->redo();
                result = m_doc->status();
            }
        }
        if (m_doc->revision() != revision) {
            // Resource paths can be reused after undo. Drop headers and pixels
            // together, keeping the user's cache budget for the new archive.
            if (assets!=m_doc->assetVersion()) {
                auto fresh=std::make_unique<Renderer>(*m_doc);
                fresh->assetRoot=m_renderer->assetRoot;
                fresh->textures.setLimit(int(budget));
                m_renderer=std::move(fresh);
            }
            if (m_selected) {
                const auto objects = m_doc->get({}, "/objects").toArray();
                const auto layout=Layout::from(*m_doc);
                m_group.removeIf([&](qint64 id){return !layout.index.contains(id);});
                if (std::none_of(objects.begin(), objects.end(), [this](const QJsonValue &obj) {
                        return obj.toObject().value("id").toInteger() == *m_selected;
                    }))
                    m_selected.reset();
            }
            if (component && m_surface) refresh();
        }
        return result;
    }
    if (name.startsWith("asset_")) {
        const auto root = args.contains("root") ? path(args.value("root").toString()) : QString();
        scene::AssetCatalog catalog(*m_doc, root);
        if (name=="asset_check") return catalog.check(id);
        return name == "asset_list" ? catalog.list(id) : catalog.extract(*id, output());
    }
    if (name=="canvas_selection") {
        QJsonArray ids;
        for (auto member : selection()) ids.append(member);
        return {{"ids",ids}};
    }
    if (name=="canvas_view") {
        const QPoint delta(qRound(args.value("dx").toDouble()),qRound(args.value("dy").toDouble()));
        if (m_surface) {
            if (args.isEmpty()) m_surface->resetZoom();
            if (args.contains("factor")) m_surface->zoomTo(args.value("factor").toDouble());
            if (!delta.isNull()) m_surface->pan(delta);
            return m_surface->state();
        }
        if (args.isEmpty()) { m_pan={}; m_zoom=1; }
        m_zoom=args.value("factor").toDouble(m_zoom);
        m_pan={qBound(-65536,m_pan.x()+delta.x(),65536),qBound(-65536,m_pan.y()+delta.y(),65536)};
        return {{"zoom",m_zoom},{"dx",m_pan.x()},{"dy",m_pan.y()}};
    }
    if (name=="canvas_nudge") {
        if (!m_selected) throw Error("Select a layer first");
        if (m_surface && (!m_surface->editing() || stale())) throw Error("Enter a current live edit view first");
        const auto dir=args.value("direction").toString();
        const QPointF step((dir=="right")-(dir=="left"),(dir=="down")-(dir=="up"));
        moveLayers(*m_doc,selection(),step*args.value("steps").toInt(1));
        if (m_surface) refresh();
        return Layout::from(*m_doc).at(*m_selected).state();
    }
    if (name=="canvas_hits") {
        QScopedValueRollback<QString> fonts(m_renderer->assetRoot);
        if (args.contains("root")) m_renderer->assetRoot=path(args.value("root").toString());
        const auto &layout=pickingLayout();
        const auto at=QPointF(args.value("x").toDouble(),args.value("y").toDouble());
        if (args.value("projectDefaults").toBool()) {
            const auto defaults=projectDefaults(*m_doc,m_renderer->assetRoot);
            return layout.hits(at,{},&defaults.layout).json(layout);
        }
        return layout.hits(at).json(layout);
    }
    if (name.startsWith("canvas_")) {
        if (name == "canvas_select") {
            if (args.contains("x") != args.contains("y") || (id && args.contains("x")))
                throw Error("Select by ID, by x and y, or omit all arguments");
            if (args.contains("x")) {
                id = pickingLayout().pick({args.value("x").toDouble(),args.value("y").toDouble()});
            }
        } else if (!id) id = m_selected;
        if (name == "canvas_select" || name == "canvas_state") {
            const auto layout=Layout::from(*m_doc);
            if (id) layout.at(*id);
            if (name == "canvas_select") {
                select(id,args.value("toggle").toBool());
                id=m_selected;
                if (m_surface && m_surface->editing() && !stale()) outline();
            }
            return id ? layout.at(*id).state() : QJsonObject{{"selected",false}};
        }
        if (!id) throw Error("Select a layer first or specify id");
        if (name=="canvas_blend") {
            if (m_surface && (!m_surface->editing() || stale())) throw Error("Enter a current live edit view first");
            const auto previous=m_doc->editStamp();
            const auto state=editLayer(*m_doc,*id,{{"blendMode",args.value("mode")}});
            if (args.contains("id")) select(id);
            if (m_surface && previous!=m_doc->editStamp()) refresh();
            return state;
        }
        if (name == "canvas_align") return alignment(*id,args,args.value("scale").toDouble(1)).json();
        auto fields = args;
        if (name == "canvas_drag" && m_guides.snap) {
            const auto delta = alignment(*id,args,1).delta;
            fields = {{"dx",delta.x()},{"dy",delta.y()}};
        }
        if (name=="canvas_drag" && !args.contains("id") && selection().size()>1) {
            moveLayers(*m_doc,selection(),{fields.value("dx").toDouble(),fields.value("dy").toDouble()});
            return Layout::from(*m_doc).at(*id).state();
        }
        const auto result = editLayer(*m_doc, *id, fields);
        if (args.contains("id")) select(id);
        return result;
    }
    auto &textures = m_renderer->textures;
    if (name == "cache_set") textures.setLimit(args.value("limitMiB").toInt());
    if (name == "cache_clear") { clearPickingLayout(); textures.clear(); }
    if (name.startsWith("cache_")) return textures.status();
    const auto entry = args.value("entry").toString();
    if (name == "tex_list") return {{"entries", textures.list()}};
    if (name == "tex_info") return textures.info(entry).json();
    if (name.endsWith("_preview") || name=="timeline_seek") {
        const int edge = args.value("maxEdge").toInt(1600);
        const int frame = args.value("frame").toInt(), time = args.value("timeMs").toInt();
        const auto dest=previewPath();
        QScopedValueRollback<QString> fonts(m_renderer->assetRoot);
        if (args.contains("root")) m_renderer->assetRoot=path(args.value("root").toString());
        Preview preview;
        if (name=="mask_preview") {
            preview={m_mask->image(),m_mask->status()};
            if (args.value("overlay").toBool()) {
                QImage overlay(m_mask->size(),QImage::Format_RGBA8888);
                if (overlay.isNull()) throw Error("Cannot allocate mask overlay");
                overlay.fill(QColor(38,38,38));
                QPainter painter(&overlay);
                painter.drawImage(overlay.rect(),m_mask->background());
                painter.drawImage(0,0,m_mask->overlay(overlay.rect()));
                painter.end();
                preview.pixels=overlay;
            }
        } else if (name=="rig_preview") {
            const auto root=args.contains("root") ? path(args.value("root").toString()) : m_renderer->assetRoot;
            auto draft=args.contains("recipe")
                ? scene::rig::Source::open(*m_doc,*id).build(args.value("recipe").toObject())
                : scene::rig::Draft::open(*m_doc,*id,root);
            if (args.contains("steps")) draft.apply(args.value("steps").toArray());
            QImage texture;
            if (args.value("texture").toBool(true)) texture=m_renderer->layer(*id,2048).pixels;
            preview=gui::rigPreview(draft,texture,args);
        } else if (name=="timeline_seek") {
            if (m_surface || m_mask) throw Error("Finish interactive playback or masking before seeking a track");
            const auto player=playerFile(m_root.isEmpty() ? args.value("player").toString() : m_player);
            preview=m_native.seek(*m_doc,player,args,m_root);
        } else if (name == "ui_preview") {
            preview = gui::Window::snapshot(*m_doc, *m_renderer, m_filename,
                args.value("layout").toString("studio"), args.value("theme").toString("dark"),
                QSize(args.value("width").toInt(1280), args.value("height").toInt(820)), m_selected, m_guides, selection(), m_pan, m_zoom);
        } else if (name == "scene_preview") {
            preview = m_renderer->scene(edge,{},{},nullptr,args.value("projectDefaults").toBool());
        } else if (id) {
            preview = m_renderer->layer(*id, edge, frame, time);
        } else {
            preview = m_renderer->texture(entry, edge, frame, time);
        }
        return deliver(preview,dest);
    }
    const auto pointer = args.value("path").toString();
    if (name == "scene_tree") return m_doc->tree();
    if (name == "scene_controls") return {{"controls", m_doc->controls()}};
    if (name == "scene_resources") return m_doc->resources(id);
    if (name == "scene_bindings") return {{"bindings", m_doc->bindings(id)}};
    if (name == "scene_get") return {{"value", m_doc->get(id, pointer)}};
    if (name == "scene_set") m_doc->set(id, pointer, args.value("value"));
    if (name == "scene_bind") m_doc->bind(id, pointer, args.value("user"));
    if (name == "scene_save") {
        const auto file=output();
        m_doc->save(file);
        m_recovery.noteSaved(file);
    }
    return m_doc->status();
}
} // namespace wpe
