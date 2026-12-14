#pragma once

#include "mission/GraphicsSettings.h"
#include "mission/dialogs/AbstractDialogModel.h"
#include "ui/ControlBindings.h"
#include "ui/SyntaxColors.h"
#include "ui/ThemeMode.h"

namespace fso::fred::dialogs {

enum class GridPlane { XY, XZ, YZ };

class PreferencesDialogModel : public AbstractDialogModel {
	Q_OBJECT

public:
	PreferencesDialogModel(QObject* parent, EditorViewport* viewport);
	~PreferencesDialogModel() override = default;

	bool apply() override;
	void reject() override;

	// General
	bool getOfferAutosaveRecovery() const;
	void setOfferAutosaveRecovery(bool value);

	int  getAutosaveIntervalSeconds() const;
	void setAutosaveIntervalSeconds(int value);

	int  getSexpNumberEveryN() const;
	void setSexpNumberEveryN(int value);

	bool getCreateBakOnSave() const;
	void setCreateBakOnSave(bool value);

	int  getUndoStackDepth() const;
	void setUndoStackDepth(int value);

	bool getMoveShipsWhenUndocking() const;
	void setMoveShipsWhenUndocking(bool value);

	bool getAlwaysSaveDisplayNames() const;
	void setAlwaysSaveDisplayNames(bool value);

	// Error Checker
	bool getCheckPotentialIssues() const;
	void setCheckPotentialIssues(bool value);

	bool getApplyAutoCorrections() const;
	void setApplyAutoCorrections(bool value);

	bool getShowSexpHelpMissionEvents() const;
	void setShowSexpHelpMissionEvents(bool value);
	bool getShowSexpHelpMissionGoals() const;
	void setShowSexpHelpMissionGoals(bool value);
	bool getShowSexpHelpMissionCutscenes() const;
	void setShowSexpHelpMissionCutscenes(bool value);
	bool getShowSexpHelpShipEditor() const;
	void setShowSexpHelpShipEditor(bool value);
	bool getShowSexpHelpWingEditor() const;
	void setShowSexpHelpWingEditor(bool value);
	bool getShowSexpHelpPropEditor() const;
	void setShowSexpHelpPropEditor(bool value);

	ThemeMode getThemeMode() const;
	void setThemeMode(ThemeMode value);

	DataMenuStyle getDataMenuStyle() const;
	void setDataMenuStyle(DataMenuStyle value);

	bool getClassicMenuLayout() const;
	void setClassicMenuLayout(bool value);

	bool getShowMusicToolbarControls() const;
	void setShowMusicToolbarControls(bool value);

	int  getToolbarIconSize() const;
	void setToolbarIconSize(int size);

	int  getOutlineLod() const;
	void setOutlineLod(int value);

	double getLabelFontScale() const;
	void setLabelFontScale(double value);

	// Syntax colors (the Events editor's Advanced view). Colors belong to the chosen scheme and are
	// per version of it; dark selects which version is read or written.
	SyntaxScheme getSyntaxScheme() const;
	void setSyntaxScheme(SyntaxScheme scheme);
	// Whether the user changed any color in this version of a scheme (it's marked with a *).
	bool syntaxSchemeHasChanges(SyntaxScheme scheme, bool dark) const;
	SyntaxStyle getSyntaxStyle(SyntaxRole role, bool dark) const;
	// The text box background and plain text color in the chosen scheme (the scheme's own, or the app
	// theme's, unless changed).
	QColor getEditorBackground(bool dark) const;
	QColor getEditorText(bool dark) const;
	bool isEditorBackgroundCustom(bool dark) const;
	bool isEditorTextCustom(bool dark) const;
	void setEditorBackground(bool dark, const QColor& color);
	void setEditorText(bool dark, const QColor& color);
	void resetEditorBackground(bool dark);
	void resetEditorText(bool dark);
	bool isSyntaxStyleCustom(SyntaxRole role, bool dark) const;
	void setSyntaxStyle(SyntaxRole role, bool dark, const SyntaxStyle& style);
	void resetSyntaxStyle(SyntaxRole role, bool dark);
	void resetAllSyntaxStyles(bool dark);
	bool getRainbowParens() const;
	void setRainbowParens(bool value);

	// Graphics. The dialog edits a whole GraphicsSettings rather than a field at a time; the
	// setter exists so edits still route through modify() and mark the model dirty.
	const GraphicsSettings& getGraphics() const;
	void setGraphics(const GraphicsSettings& value);

	// Controls
	QKeySequence getControlKey(ControlAction action) const;
	void setControlKey(ControlAction action, const QKeySequence& sequence);
	void resetControlDefaults();
	// Which Ctrl+click combination places each kind of object (indexed like CreateKind). Giving a
	// kind another kind's combination swaps the two, so the three always differ.
	PlacementModifier getPlacementModifier(int kind) const;
	void setPlacementModifier(int kind, PlacementModifier modifier);

	bool getInvertOrbitX() const;
	void setInvertOrbitX(bool value);
	bool getInvertOrbitY() const;
	void setInvertOrbitY(bool value);
	bool getOrbitSelectionMidpoint() const;
	void setOrbitSelectionMidpoint(bool value);

	// Grid
	int getGridCenterX() const;
	int getGridCenterY() const;
	int getGridCenterZ() const;
	void setGridCenterX(int value);
	void setGridCenterY(int value);
	void setGridCenterZ(int value);

	GridPlane getGridPlane() const;
	void setGridPlane(GridPlane plane);
	void resetGrid();

private:
	// General
	bool _offerAutosaveRecovery;
	int  _autosaveIntervalSeconds;
	int  _sexpNumberEveryN;
	bool _createBakOnSave;
	int  _undoStackDepth;
	bool _moveShipsWhenUndocking;
	bool _alwaysSaveDisplayNames;
	bool _checkPotentialIssues;
	bool _applyAutoCorrections;
	bool _showSexpHelpMissionEvents;
	bool _showSexpHelpMissionGoals;
	bool _showSexpHelpMissionCutscenes;
	bool _showSexpHelpShipEditor;
	bool _showSexpHelpWingEditor;
	bool _showSexpHelpPropEditor;
	ThemeMode _themeMode;
	DataMenuStyle _dataMenuStyle;
	bool _classicMenuLayout;
	bool _showMusicToolbarControls;
	int  _toolbarIconSize;
	int  _outlineLod;
	float _labelFontScale;
	SyntaxColorSettings _syntax;

	GraphicsSettings _graphics;

	// Controls
	std::map<ControlAction, QKeySequence> _controlKeys;
	PlacementModifiers _placement = ControlBindings::defaultPlacementModifiers();
	bool _invertOrbitX;
	bool _invertOrbitY;
	bool _orbitSelectionMidpoint;

	// Grid
	int _gridCenterX;
	int _gridCenterY;
	int _gridCenterZ;
	GridPlane _gridPlane;
};

} // namespace fso::fred::dialogs
