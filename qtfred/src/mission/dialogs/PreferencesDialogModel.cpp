#include "PreferencesDialogModel.h"

#include "mission/EditorViewport.h"
#include "ui/Theme.h"
#include "mission/missiongrid.h"
#include "math/vecmat.h"

namespace fso::fred::dialogs {

PreferencesDialogModel::PreferencesDialogModel(QObject* parent, EditorViewport* viewport)
	: AbstractDialogModel(parent, viewport)
	, _offerAutosaveRecovery(viewport->Offer_autosave_recovery)
	, _autosaveIntervalSeconds(viewport->autosave_interval_seconds)
	, _sexpNumberEveryN(viewport->sexp_number_every_n)
	, _createBakOnSave(viewport->Create_bak_on_save)
	, _undoStackDepth(viewport->undo_stack_depth)
	, _moveShipsWhenUndocking(viewport->Move_ships_when_undocking)
	, _alwaysSaveDisplayNames(viewport->Always_save_display_names)
	, _checkPotentialIssues(viewport->Error_checker_checks_potential_issues)
	, _applyAutoCorrections(viewport->Error_checker_apply_auto_corrections)
	, _showSexpHelpMissionEvents(viewport->Show_sexp_help_mission_events)
	, _showSexpHelpMissionGoals(viewport->Show_sexp_help_mission_goals)
	, _showSexpHelpMissionCutscenes(viewport->Show_sexp_help_mission_cutscenes)
	, _showSexpHelpShipEditor(viewport->Show_sexp_help_ship_editor)
	, _showSexpHelpWingEditor(viewport->Show_sexp_help_wing_editor)
	, _showSexpHelpPropEditor(viewport->Show_sexp_help_prop_editor)
	, _themeMode(viewport->Theme_mode)
	, _dataMenuStyle(viewport->Data_menu_style)
	, _classicMenuLayout(viewport->Classic_menu_layout)
	, _showMusicToolbarControls(viewport->Show_music_toolbar_controls)
	, _toolbarIconSize(viewport->toolbar_icon_size)
	, _outlineLod(viewport->view.Outline_lod)
	, _labelFontScale(viewport->view.Label_font_scale)
	, _syntax(SyntaxColorScheme::instance().settings())
	, _graphics(viewport->view.Graphics)
	, _invertOrbitX(viewport->camera.getInvertOrbitX())
	, _invertOrbitY(viewport->camera.getInvertOrbitY())
	, _orbitSelectionMidpoint(viewport->camera.getOrbitSelectionMidpoint())
	, _gridCenterX(static_cast<int>(viewport->The_grid->center.xyz.x))
	, _gridCenterY(static_cast<int>(viewport->The_grid->center.xyz.y))
	, _gridCenterZ(static_cast<int>(viewport->The_grid->center.xyz.z))
{
	auto& bindings = ControlBindings::instance();
	for (const auto& def : bindings.definitions()) {
		_controlKeys.emplace(def.action, bindings.keyFor(def.action));
	}
	_placement = bindings.placementModifiers();

	// Detect current grid plane from the normal vector (uvec)
	const auto& uvec = viewport->The_grid->gmatrix.vec.uvec;
	if (uvec.xyz.y != 0.0f) {
		_gridPlane = GridPlane::XZ;
	} else if (uvec.xyz.z != 0.0f) {
		_gridPlane = GridPlane::XY;
	} else {
		_gridPlane = GridPlane::YZ;
	}
}

bool PreferencesDialogModel::apply() {
	const bool themeModeChanged = (_viewport->Theme_mode != _themeMode);

	_viewport->Offer_autosave_recovery   = _offerAutosaveRecovery;
	_viewport->autosave_interval_seconds = _autosaveIntervalSeconds;
	_viewport->sexp_number_every_n       = _sexpNumberEveryN;
	_viewport->Create_bak_on_save        = _createBakOnSave;
	_viewport->undo_stack_depth          = _undoStackDepth;
	_viewport->Move_ships_when_undocking = _moveShipsWhenUndocking;
	_viewport->Always_save_display_names                = _alwaysSaveDisplayNames;
	_viewport->Error_checker_checks_potential_issues    = _checkPotentialIssues;
	_viewport->Error_checker_apply_auto_corrections     = _applyAutoCorrections;
	_viewport->Show_sexp_help_mission_events    = _showSexpHelpMissionEvents;
	_viewport->Show_sexp_help_mission_goals     = _showSexpHelpMissionGoals;
	_viewport->Show_sexp_help_mission_cutscenes = _showSexpHelpMissionCutscenes;
	_viewport->Show_sexp_help_ship_editor       = _showSexpHelpShipEditor;
	_viewport->Show_sexp_help_wing_editor       = _showSexpHelpWingEditor;
	_viewport->Show_sexp_help_prop_editor       = _showSexpHelpPropEditor;
	_viewport->Theme_mode                       = _themeMode;
	_viewport->Data_menu_style                  = _dataMenuStyle;
	_viewport->Classic_menu_layout              = _classicMenuLayout;
	_viewport->Show_music_toolbar_controls      = _showMusicToolbarControls;
	_viewport->toolbar_icon_size                = _toolbarIconSize;
	_viewport->view.Outline_lod                 = _outlineLod;
	_viewport->view.Label_font_scale            = _labelFontScale;
	_viewport->view.Graphics                    = _graphics;
	// Only some of these can take effect now; the rest need a restart (see GraphicsSettings).
	_viewport->view.Graphics.applyLive();
	_viewport->camera.setInvertOrbitX(_invertOrbitX);
	_viewport->camera.setInvertOrbitY(_invertOrbitY);
	_viewport->camera.setOrbitSelectionMidpoint(_orbitSelectionMidpoint);

	// Saves them and restyles any open highlighter (a no-op when unchanged).
	SyntaxColorScheme::instance().setSettings(_syntax);

	_viewport->saveSettings();
	if (themeModeChanged) {
		applyEditorTheme(_themeMode);
	}

	auto& bindings = ControlBindings::instance();
	for (const auto& entry : _controlKeys) {
		bindings.setKey(entry.first, entry.second);
	}
	bindings.setPlacementModifiers(_placement);
	bindings.save();

	// Only rebuild the grid when its settings actually changed. apply() runs on every
	// preference change, and an unnecessary rebuild has visible side effects (e.g. it would
	// re-derive the grid plane orientation each time).
	const auto& curUvec = _viewport->The_grid->gmatrix.vec.uvec;
	GridPlane curPlane;
	if (curUvec.xyz.y != 0.0f) {
		curPlane = GridPlane::XZ;
	} else if (curUvec.xyz.z != 0.0f) {
		curPlane = GridPlane::XY;
	} else {
		curPlane = GridPlane::YZ;
	}

	const bool gridChanged = _gridPlane != curPlane
		|| _gridCenterX != static_cast<int>(_viewport->The_grid->center.xyz.x)
		|| _gridCenterY != static_cast<int>(_viewport->The_grid->center.xyz.y)
		|| _gridCenterZ != static_cast<int>(_viewport->The_grid->center.xyz.z);

	if (gridChanged) {
		_viewport->The_grid->center.xyz.x = static_cast<float>(_gridCenterX);
		_viewport->The_grid->center.xyz.y = static_cast<float>(_gridCenterY);
		_viewport->The_grid->center.xyz.z = static_cast<float>(_gridCenterZ);

		switch (_gridPlane) {
		case GridPlane::XY:
			_viewport->The_grid->gmatrix.vec.fvec = vmd_x_vector;
			_viewport->The_grid->gmatrix.vec.rvec = vmd_y_vector;
			break;
		case GridPlane::XZ:
			// fvec/rvec must be ordered so that uvec = fvec x rvec points +Y, matching
			// create_default_grid(); the reverse (X, Z) yields a -Y normal that flips the
			// grid plane and turns the orbit camera upside down.
			_viewport->The_grid->gmatrix.vec.fvec = vmd_z_vector;
			_viewport->The_grid->gmatrix.vec.rvec = vmd_x_vector;
			break;
		case GridPlane::YZ:
			_viewport->The_grid->gmatrix.vec.fvec = vmd_y_vector;
			_viewport->The_grid->gmatrix.vec.rvec = vmd_z_vector;
			break;
		}

		modify_grid(_viewport->The_grid);
	}

	return true;
}

void PreferencesDialogModel::reject() {
	// Nothing to do — data sources are not modified until apply()
}

bool PreferencesDialogModel::getOfferAutosaveRecovery() const { return _offerAutosaveRecovery; }
void PreferencesDialogModel::setOfferAutosaveRecovery(bool value) { modify(_offerAutosaveRecovery, value); }

int  PreferencesDialogModel::getAutosaveIntervalSeconds() const { return _autosaveIntervalSeconds; }
void PreferencesDialogModel::setAutosaveIntervalSeconds(int value) { modify(_autosaveIntervalSeconds, value); }

int  PreferencesDialogModel::getSexpNumberEveryN() const { return _sexpNumberEveryN; }
void PreferencesDialogModel::setSexpNumberEveryN(int value) { modify(_sexpNumberEveryN, value); }

bool PreferencesDialogModel::getCreateBakOnSave() const { return _createBakOnSave; }
void PreferencesDialogModel::setCreateBakOnSave(bool value) { modify(_createBakOnSave, value); }

int  PreferencesDialogModel::getUndoStackDepth() const { return _undoStackDepth; }
void PreferencesDialogModel::setUndoStackDepth(int value) { modify(_undoStackDepth, value); }

bool PreferencesDialogModel::getMoveShipsWhenUndocking() const { return _moveShipsWhenUndocking; }
void PreferencesDialogModel::setMoveShipsWhenUndocking(bool value) { modify(_moveShipsWhenUndocking, value); }

bool PreferencesDialogModel::getAlwaysSaveDisplayNames() const { return _alwaysSaveDisplayNames; }
void PreferencesDialogModel::setAlwaysSaveDisplayNames(bool value) { modify(_alwaysSaveDisplayNames, value); }

bool PreferencesDialogModel::getCheckPotentialIssues() const { return _checkPotentialIssues; }
void PreferencesDialogModel::setCheckPotentialIssues(bool value) { modify(_checkPotentialIssues, value); }

bool PreferencesDialogModel::getApplyAutoCorrections() const { return _applyAutoCorrections; }
void PreferencesDialogModel::setApplyAutoCorrections(bool value) { modify(_applyAutoCorrections, value); }

bool PreferencesDialogModel::getShowSexpHelpMissionEvents() const { return _showSexpHelpMissionEvents; }
void PreferencesDialogModel::setShowSexpHelpMissionEvents(bool value) { modify(_showSexpHelpMissionEvents, value); }
bool PreferencesDialogModel::getShowSexpHelpMissionGoals() const { return _showSexpHelpMissionGoals; }
void PreferencesDialogModel::setShowSexpHelpMissionGoals(bool value) { modify(_showSexpHelpMissionGoals, value); }
bool PreferencesDialogModel::getShowSexpHelpMissionCutscenes() const { return _showSexpHelpMissionCutscenes; }
void PreferencesDialogModel::setShowSexpHelpMissionCutscenes(bool value) { modify(_showSexpHelpMissionCutscenes, value); }
bool PreferencesDialogModel::getShowSexpHelpShipEditor() const { return _showSexpHelpShipEditor; }
void PreferencesDialogModel::setShowSexpHelpShipEditor(bool value) { modify(_showSexpHelpShipEditor, value); }
bool PreferencesDialogModel::getShowSexpHelpWingEditor() const { return _showSexpHelpWingEditor; }
void PreferencesDialogModel::setShowSexpHelpWingEditor(bool value) { modify(_showSexpHelpWingEditor, value); }
bool PreferencesDialogModel::getShowSexpHelpPropEditor() const { return _showSexpHelpPropEditor; }
void PreferencesDialogModel::setShowSexpHelpPropEditor(bool value) { modify(_showSexpHelpPropEditor, value); }

ThemeMode PreferencesDialogModel::getThemeMode() const { return _themeMode; }
void PreferencesDialogModel::setThemeMode(ThemeMode value) { modify(_themeMode, value); }

DataMenuStyle PreferencesDialogModel::getDataMenuStyle() const { return _dataMenuStyle; }
void PreferencesDialogModel::setDataMenuStyle(DataMenuStyle value) { modify(_dataMenuStyle, value); }

bool PreferencesDialogModel::getClassicMenuLayout() const { return _classicMenuLayout; }
void PreferencesDialogModel::setClassicMenuLayout(bool value) { modify(_classicMenuLayout, value); }

bool PreferencesDialogModel::getShowMusicToolbarControls() const { return _showMusicToolbarControls; }
void PreferencesDialogModel::setShowMusicToolbarControls(bool value) { modify(_showMusicToolbarControls, value); }

int  PreferencesDialogModel::getToolbarIconSize() const { return _toolbarIconSize; }
void PreferencesDialogModel::setToolbarIconSize(int size) { modify(_toolbarIconSize, size); }

int  PreferencesDialogModel::getOutlineLod() const { return _outlineLod; }
void PreferencesDialogModel::setOutlineLod(int value) { modify(_outlineLod, value); }

double PreferencesDialogModel::getLabelFontScale() const { return _labelFontScale; }

SyntaxScheme PreferencesDialogModel::getSyntaxScheme() const
{
	return _syntax.scheme;
}

void PreferencesDialogModel::setSyntaxScheme(SyntaxScheme scheme)
{
	modify(_syntax.scheme, scheme);
}

bool PreferencesDialogModel::syntaxSchemeHasChanges(SyntaxScheme scheme, bool dark) const
{
	return _syntax.hasOverrides(scheme, dark);
}

QColor PreferencesDialogModel::getEditorBackground(bool dark) const
{
	const auto& over = _syntax.editorOverrides[static_cast<int>(_syntax.scheme)][dark ? 1 : 0].background;
	return over ? *over : SyntaxColorScheme::defaultEditorColors(_syntax.scheme, dark).background;
}

QColor PreferencesDialogModel::getEditorText(bool dark) const
{
	const auto& over = _syntax.editorOverrides[static_cast<int>(_syntax.scheme)][dark ? 1 : 0].text;
	return over ? *over : SyntaxColorScheme::defaultEditorColors(_syntax.scheme, dark).text;
}

bool PreferencesDialogModel::isEditorBackgroundCustom(bool dark) const
{
	return _syntax.editorOverrides[static_cast<int>(_syntax.scheme)][dark ? 1 : 0].background.has_value();
}

bool PreferencesDialogModel::isEditorTextCustom(bool dark) const
{
	return _syntax.editorOverrides[static_cast<int>(_syntax.scheme)][dark ? 1 : 0].text.has_value();
}

void PreferencesDialogModel::setEditorBackground(bool dark, const QColor& color)
{
	// picking exactly the default stores no change, as for the role colors
	std::optional<QColor> next;
	if (color != SyntaxColorScheme::defaultEditorColors(_syntax.scheme, dark).background)
		next = color;
	modify(_syntax.editorOverrides[static_cast<int>(_syntax.scheme)][dark ? 1 : 0].background, next);
}

void PreferencesDialogModel::setEditorText(bool dark, const QColor& color)
{
	std::optional<QColor> next;
	if (color != SyntaxColorScheme::defaultEditorColors(_syntax.scheme, dark).text)
		next = color;
	modify(_syntax.editorOverrides[static_cast<int>(_syntax.scheme)][dark ? 1 : 0].text, next);
}

void PreferencesDialogModel::resetEditorBackground(bool dark)
{
	modify(_syntax.editorOverrides[static_cast<int>(_syntax.scheme)][dark ? 1 : 0].background, std::optional<QColor>());
}

void PreferencesDialogModel::resetEditorText(bool dark)
{
	modify(_syntax.editorOverrides[static_cast<int>(_syntax.scheme)][dark ? 1 : 0].text, std::optional<QColor>());
}

SyntaxStyle PreferencesDialogModel::getSyntaxStyle(SyntaxRole role, bool dark) const
{
	const auto& over = _syntax.overrides[static_cast<int>(_syntax.scheme)][dark ? 1 : 0][static_cast<int>(role)];
	return over ? *over : SyntaxColorScheme::defaultStyle(_syntax.scheme, role, dark);
}

bool PreferencesDialogModel::isSyntaxStyleCustom(SyntaxRole role, bool dark) const
{
	return _syntax.overrides[static_cast<int>(_syntax.scheme)][dark ? 1 : 0][static_cast<int>(role)].has_value();
}

void PreferencesDialogModel::setSyntaxStyle(SyntaxRole role, bool dark, const SyntaxStyle& style)
{
	auto& over = _syntax.overrides[static_cast<int>(_syntax.scheme)][dark ? 1 : 0][static_cast<int>(role)];
	// Picking exactly the scheme's own style stores no override, so the role keeps following the
	// scheme if its colors change in a later build.
	std::optional<SyntaxStyle> next;
	if (style != SyntaxColorScheme::defaultStyle(_syntax.scheme, role, dark))
		next = style;
	modify(over, next);
}

void PreferencesDialogModel::resetSyntaxStyle(SyntaxRole role, bool dark)
{
	modify(_syntax.overrides[static_cast<int>(_syntax.scheme)][dark ? 1 : 0][static_cast<int>(role)],
		std::optional<SyntaxStyle>());
}

void PreferencesDialogModel::resetAllSyntaxStyles(bool dark)
{
	// only the version of the chosen scheme that's showing; the other keeps its changes
	auto cleared = _syntax.overrides;
	for (auto& over : cleared[static_cast<int>(_syntax.scheme)][dark ? 1 : 0])
		over.reset();
	modify(_syntax.overrides, cleared);
	modify(_syntax.editorOverrides[static_cast<int>(_syntax.scheme)][dark ? 1 : 0], SyntaxEditorOverrides());
}

bool PreferencesDialogModel::getRainbowParens() const { return _syntax.rainbowParens; }
void PreferencesDialogModel::setRainbowParens(bool value) { modify(_syntax.rainbowParens, value); }
void PreferencesDialogModel::setLabelFontScale(double value) { modify(_labelFontScale, static_cast<float>(value)); }

const GraphicsSettings& PreferencesDialogModel::getGraphics() const { return _graphics; }
void PreferencesDialogModel::setGraphics(const GraphicsSettings& value) { modify(_graphics, value); }

QKeySequence PreferencesDialogModel::getControlKey(ControlAction action) const {
	auto it = _controlKeys.find(action);
	Assertion(it != _controlKeys.end(), "Unknown control action!");
	return it->second;
}

void PreferencesDialogModel::setControlKey(ControlAction action, const QKeySequence& sequence) {
	auto it = _controlKeys.find(action);
	Assertion(it != _controlKeys.end(), "Unknown control action!");
	modify(it->second, sequence);
}

bool PreferencesDialogModel::getInvertOrbitX() const { return _invertOrbitX; }
void PreferencesDialogModel::setInvertOrbitX(bool value) { modify(_invertOrbitX, value); }

bool PreferencesDialogModel::getInvertOrbitY() const { return _invertOrbitY; }
void PreferencesDialogModel::setInvertOrbitY(bool value) { modify(_invertOrbitY, value); }

bool PreferencesDialogModel::getOrbitSelectionMidpoint() const { return _orbitSelectionMidpoint; }
void PreferencesDialogModel::setOrbitSelectionMidpoint(bool value) { modify(_orbitSelectionMidpoint, value); }

void PreferencesDialogModel::resetControlDefaults() {
	auto& bindings = ControlBindings::instance();
	for (const auto& def : bindings.definitions()) {
		modify(_controlKeys[def.action], def.defaultKey);
	}
	modify(_placement, ControlBindings::defaultPlacementModifiers());
}

PlacementModifier PreferencesDialogModel::getPlacementModifier(int kind) const {
	Assertion(static_cast<size_t>(kind) < _placement.size(), "Unknown placement kind!");
	return _placement[kind];
}

void PreferencesDialogModel::setPlacementModifier(int kind, PlacementModifier modifier) {
	Assertion(static_cast<size_t>(kind) < _placement.size(), "Unknown placement kind!");
	auto placement = _placement;
	// the kind that had this combination takes over the one being replaced
	for (auto& m : placement) {
		if (m == modifier)
			m = _placement[kind];
	}
	placement[kind] = modifier;
	modify(_placement, placement);
}

int PreferencesDialogModel::getGridCenterX() const { return _gridCenterX; }
int PreferencesDialogModel::getGridCenterY() const { return _gridCenterY; }
int PreferencesDialogModel::getGridCenterZ() const { return _gridCenterZ; }
void PreferencesDialogModel::setGridCenterX(int value) { modify(_gridCenterX, value); }
void PreferencesDialogModel::setGridCenterY(int value) { modify(_gridCenterY, value); }
void PreferencesDialogModel::setGridCenterZ(int value) { modify(_gridCenterZ, value); }

GridPlane PreferencesDialogModel::getGridPlane() const { return _gridPlane; }
void PreferencesDialogModel::setGridPlane(GridPlane plane) { modify(_gridPlane, plane); }

void PreferencesDialogModel::resetGrid() {
	modify(_gridCenterX, 0);
	modify(_gridCenterY, 0);
	modify(_gridCenterZ, 0);
	modify(_gridPlane, GridPlane::XZ);
}

} // namespace fso::fred::dialogs
