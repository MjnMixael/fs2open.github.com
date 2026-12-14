#include "FredView.h"
#include "ui_FredView.h"

#include <algorithm>

#include <ui/util/default_dir.h>
#include <parse/sexp.h>

#include <QDir>
#include <QFileDialog>
#include <QPointer>
#include <QFileInfo>
#include <QInputDialog>
#include <QMessageBox>
#include <QDebug>
#include <QKeyEvent>
#include <QLineEdit>
#include <QAbstractSpinBox>
#include <QToolBar>
#include <QFrame>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QMenu>
#include <QApplication>
#include <QClipboard>
#include <QGuiApplication>
#include <QProcess>
#include <QSignalBlocker>
#include <QStyle>
#include <QSettings>
#include <QShortcut>
#include <QDateTime>
#include <QPainter>
#include <QVariantAnimation>
#include <QEasingCurve>

#include <project.h>

#include <qevent.h>
#include <FredApplication.h>
#include <ui/dialogs/ShipEditor/ShipEditorDialog.h>
#include <ui/dialogs/WingEditorDialog.h>
#include <ui/dialogs/PropEditorDialog.h>
#include <ui/panels/SceneBrowserPanel.h>
#include <ui/dialogs/MissionEventsDialog.h>
#include <mission/dialogs/MissionEventsDialogModel.h>
#include <ui/dialogs/AsteroidEditorDialog.h>
#include <ui/dialogs/VolumetricNebulaDialog.h>
#include <ui/dialogs/BriefingEditorDialog.h>
#include <ui/dialogs/CoordinatePointEditorDialog.h>
#include <ui/dialogs/WaypointEditorDialog.h>
#include <object/object.h>
#include <ui/dialogs/ReorderDialog.h>
#include <object/waypoint.h>
#include <ui/dialogs/WaypointPathGeneratorDialog.h>
#include <ui/dialogs/JumpNodeEditorDialog.h>
#include <ui/dialogs/CampaignEditorDialog.h>
#include <ui/dialogs/MissionGoalsDialog.h>
#include <ui/dialogs/ObjectOrientEditorDialog.h>
#include <ui/dialogs/MissionSpecDialog.h>
#include <ui/dialogs/MissionCutscenesDialog.h>
#include <ui/dialogs/FormWingDialog.h>
#include <ui/dialogs/AboutDialog.h>
#include <ui/dialogs/HelpTopicsDialog.h>
#include <ui/dialogs/MissionStatsDialog.h>
#include <ui/dialogs/BackgroundEditorDialog.h>
#include <ui/dialogs/ShieldSystemDialog.h>
#include <ui/dialogs/GlobalShipFlagsDialog.h>
#include <ui/dialogs/VoiceActingManager.h>
#include <globalincs/linklist.h>
#include <missioneditor/common.h>
#include <ui/dialogs/FictionViewerDialog.h>
#include <ui/dialogs/CommandBriefingDialog.h>
#include <ui/dialogs/DebriefingDialog.h>
#include <ui/dialogs/ReinforcementsEditorDialog.h>
#include <ui/dialogs/TeamLoadoutDialog.h>
#include <ui/dialogs/VariableDialog.h>
#include <ui/dialogs/MusicPlayerDialog.h>
#include <ui/dialogs/RelativeCoordinatesDialog.h>
#include <ui/dialogs/SaveAsTemplateDialog.h>
#include <ui/dialogs/TemplateBrowserDialog.h>
#include <ui/dialogs/PreferencesDialog.h>
#include <ui/dialogs/LayerManagerDialog.h>
#include <ui/dialogs/ErrorCheckerDialog.h>
#include <ui/util/ErrorChecker.h>
#include <ui/ControlBindings.h>
#include <iff_defs/iff_defs.h>

#include "mission/Editor.h"
#include "mission/MusicPlayer.h"
#include "ui/dialogs/General/CheckBoxListDialog.h"
#include "mission/commands/CameraTransformCommand.h"
#include "mission/commands/FredCommands.h"
#include "mission/management.h"
#include "ui/Theme.h"
#include <prop/prop.h>
#include "asteroid/asteroid.h"
#include "mission/missionparse.h"
#include "nebula/volumetrics.h"
#include "missioneditor/missionsave.h"

#include "widgets/ObjectComboBox.h"
#include "widgets/data_list_menu.h"

#include "util.h"
#include "mission/object.h"

// Forward-declare global-scope function before entering any namespace
SCP_string cmdline_build_string();

namespace {

template<typename T>
void copyActionSettings(QAction* action, T* target) {
	Q_ASSERT(action->isCheckable());

	// Double negate so that integers get promoted to a "true" boolean
	action->setChecked(!!(*target));
}

// A translucent overlay that sweeps a soft white gleam left-to-right across
// the status bar as its progress goes 0 -> 1. Used to celebrate a mission save.
class StatusShineOverlay : public QWidget {
public:
	explicit StatusShineOverlay(QWidget* parent) : QWidget(parent) {
		setAttribute(Qt::WA_TransparentForMouseEvents);
		setAttribute(Qt::WA_NoSystemBackground);
		setAttribute(Qt::WA_TranslucentBackground);
	}

	void setProgress(qreal p) {
		_p = p;
		update();
	}

protected:
	void paintEvent(QPaintEvent*) override {
		if (_p <= 0.0 || _p >= 1.0 || width() <= 0)
			return;

		const qreal w = width();
		const qreal bandW = w * 0.5;    // width of the gleam
		const qreal half = bandW / 2.0;
		// The band center travels from fully off the left edge to fully off the
		// right, so the gleam completely leaves the bar before the overlay vanishes.
		const qreal center = -half + _p * (w + bandW);

		QLinearGradient grad(center - half, 0.0, center + half, 0.0);

		grad.setColorAt(0.0, QColor(255, 255, 255, 0));
		grad.setColorAt(0.5, QColor(255, 255, 255, 170));
		grad.setColorAt(1.0, QColor(255, 255, 255, 0));

		QPainter painter(this);
		painter.fillRect(rect(), grad);
	}

private:
	qreal _p = 0.0;
};

}

namespace fso {
namespace fred {

FredView::FredView(QWidget* parent) : QMainWindow(parent), ui(new Ui::FredView()) {
	ui->setupUi(this);
	applyMenuLayout(false);
	enforceSideDockAreas();

	setFocusPolicy(Qt::NoFocus);
	setFocusProxy(ui->centralWidget);

	// Undo/Redo infrastructure — stacks created here so dialogs can register before setEditor() is called
	_undoGroup   = new QUndoGroup(this);
	_mainStack   = new QUndoStack(_undoGroup);
	_cameraStack = new QUndoStack(this);
	_undoGroup->setActiveStack(_mainStack);

	// These actions' shortcuts are window-scoped (the default): every editing
	// window owns its own Ctrl+Z/Ctrl+Y — modal dialogs via setupDialogUndo(),
	// direct-edit dialogs via installMainStackUndoShortcuts() — so shortcut
	// delivery never depends on reaching another window's actions.
	_undoAction  = _undoGroup->createUndoAction(this, tr("&Undo"));
	_undoAction->setShortcuts(QKeySequence::Undo);
	_redoAction  = _undoGroup->createRedoAction(this, tr("&Redo"));
	_redoAction->setShortcuts(QKeySequence::Redo);
	// QKeySequence::Redo includes Ctrl+Shift+Z on Windows and Linux, which conflicts
	// with the camera undo shortcut below. Strip it so only Ctrl+Y remains.
	{
		QList<QKeySequence> redoShortcuts = _redoAction->shortcuts();
		redoShortcuts.removeAll(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z));
		_redoAction->setShortcuts(redoShortcuts);
	}

	// Text editors (QLineEdit, and the editors inside spin boxes / editable combos) claim
	// Ctrl+Z/Y by accepting the ShortcutOverride event, which would shadow the mission undo.
	// This filter lets a focused field keep its own text undo only while it actually has
	// something to undo; once its local history is empty the keystroke falls through to the
	// window's mission/dialog undo actions. See eventFilter() below.
	qApp->installEventFilter(this);

	// Camera undo/redo are plain actions (not createUndoAction) so their
	// enabled state can be gated: camera history is main-viewport state, so
	// the shortcuts and menu items are only live while the main stack is
	// active — a focused dialog must not move the camera behind itself.
	_undoCameraAction = new QAction(tr("Undo View Change"), this);
	_undoCameraAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z));
	connect(_undoCameraAction, &QAction::triggered, this, [this]() { _cameraStack->undo(); });
	_redoCameraAction = new QAction(tr("Redo View Change"), this);
	_redoCameraAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Y));
	connect(_redoCameraAction, &QAction::triggered, this, [this]() { _cameraStack->redo(); });

	auto updateCameraUndoActions = [this]() {
		const bool mainActive = _undoGroup->activeStack() == _mainStack;
		_undoCameraAction->setEnabled(mainActive && _cameraStack->canUndo());
		_redoCameraAction->setEnabled(mainActive && _cameraStack->canRedo());
	};
	connect(_cameraStack, &QUndoStack::canUndoChanged, this, updateCameraUndoActions);
	connect(_cameraStack, &QUndoStack::canRedoChanged, this, updateCameraUndoActions);
	connect(_undoGroup, &QUndoGroup::activeStackChanged, this, updateCameraUndoActions);
	updateCameraUndoActions();

	// Insert Undo/Redo before the first item in menuEdit
	ui->menuEdit->insertAction(ui->menuEdit->actions().first(), _redoAction);
	ui->menuEdit->insertAction(_redoAction, _undoAction);
	ui->menuEdit->insertSeparator(ui->menuEdit->actions().at(2)); // separator after Redo

	// Insert camera undo/redo after actionRestore_Camera_Pos in menuView
	QAction* insertAfter = ui->actionRestore_Camera_Pos;
	ui->menuView->insertAction(ui->menuView->actions().at(ui->menuView->actions().indexOf(insertAfter) + 1), _redoCameraAction);
	ui->menuView->insertAction(_redoCameraAction, _undoCameraAction);

	// This is not possible to do with the designer
	ui->actionNew->setShortcuts(QKeySequence::New);
	ui->actionOpen->setShortcuts(QKeySequence::Open);
	ui->actionSave->setShortcuts(QKeySequence::Save);
	ui->actionExit->setShortcuts(QKeySequence::Quit);
	ui->actionDelete->setShortcuts(QKeySequence::Delete);

	connect(ui->actionOpen, &QAction::triggered, this, &FredView::openLoadMissionDialog);
	connect(ui->actionNew, &QAction::triggered, this, &FredView::newMission);

	// Save Format actions are mutually exclusive
	auto* saveFormatGroup = new QActionGroup(this);
	saveFormatGroup->addAction(ui->actionFS2_Open);
	saveFormatGroup->addAction(ui->actionFS2_Retail);
	saveFormatGroup->addAction(ui->actionFS2_Compatibility);

	connect(fredApp, &FredApplication::onIdle, this, &FredView::updateUI);

	// TODO: Hook this up with the modified state of the mission
	setWindowModified(false);

	updateRecentFileList();

	initializeStatusBar();
	initializePopupMenus();

	initializeGroupActions();

	connect(ui->actionPreferences, &QAction::triggered, this, [this]() {
		dialogs::PreferencesDialog preferencesDialog(this, _viewport);
		preferencesDialog.exec();
		if (_viewport) {
			// Qt ignores setUndoLimit() on a non-empty stack; a new depth takes
			// effect at the next mission load (see on_mission_loaded), which is
			// the only point the stacks are guaranteed empty.
			if (_mainStack->count() == 0) {
				_mainStack->setUndoLimit(_viewport->undo_stack_depth);
			}
			if (_cameraStack->count() == 0) {
				_cameraStack->setUndoLimit(_viewport->undo_stack_depth);
			}
		}
	});

	connect(ui->actionManage_Layers, &QAction::triggered, this, [this]() { openLayerManagerDialog(); });
	connect(ui->actionUnhide_Layers, &QAction::triggered, this, [this]() {
		if (_viewport != nullptr) {
			_viewport->showAllLayers();
		}
	});

	using fso::fred::bindThemeIcon;
	bindThemeIcon(ui->actionSelect,        QStringLiteral("select"));
	bindThemeIcon(ui->actionSelectMove,    QStringLiteral("selectmove"));
	bindThemeIcon(ui->actionSelectRotate,  QStringLiteral("selectrot"));
	bindThemeIcon(ui->actionConstrainX,    QStringLiteral("constx"));
	bindThemeIcon(ui->actionConstrainY,    QStringLiteral("consty"));
	bindThemeIcon(ui->actionConstrainZ,    QStringLiteral("constz"));
	bindThemeIcon(ui->actionConstrainXZ,   QStringLiteral("constxz"));
	bindThemeIcon(ui->actionConstrainYZ,   QStringLiteral("constyz"));
	bindThemeIcon(ui->actionConstrainXY,   QStringLiteral("constxy"));
	bindThemeIcon(ui->actionSceneBrowser, QStringLiteral("selectlist"));
	bindThemeIcon(ui->actionSelectionLock, QStringLiteral("selectlock"));
	bindThemeIcon(ui->actionWingForm,      QStringLiteral("wingform"));
	bindThemeIcon(ui->actionWingDisband,   QStringLiteral("wingdisband"));
	bindThemeIcon(ui->actionZoomSelected,  QStringLiteral("zoomsel"));
	bindThemeIcon(ui->actionZoomExtents,   QStringLiteral("zoomext"));
	bindThemeIcon(ui->actionShowDistances, QStringLiteral("showdist"));
	bindThemeIcon(ui->actionOrbitSelected, QStringLiteral("orbitsel"));
	bindThemeIcon(ui->actionManage_Layers, QStringLiteral("layers"));
	bindThemeIcon(ui->actionUnhide_Layers, QStringLiteral("unhide"));
}

FredView::~FredView()
{
	disconnect(_browserPanel, &QDockWidget::visibilityChanged, this, nullptr);
}

void FredView::setEditor(Editor* editor, EditorViewport* viewport) {
	Assertion(fred == nullptr, "Resetting the editor is currently not supported!");
	Assertion(_viewport == nullptr, "Resetting the viewport is currently not supported!");

	fred = editor;
	_viewport = viewport;

	fred->setUndoStack(_mainStack);
	_mainStack->setUndoLimit(_viewport->undo_stack_depth);
	_cameraStack->setUndoLimit(_viewport->undo_stack_depth);

	setIconSize(QSize(_viewport->toolbar_icon_size, _viewport->toolbar_icon_size));
	applyMenuLayout(_viewport->Classic_menu_layout);

	// Let the viewport use us for displaying dialogs
	_viewport->dialogProvider = this;

	ui->centralWidget->setEditor(editor, _viewport);

	// A combo box cannot be added by the designer so we do that manually here
	// This needs to be done since the viewport pointer is not valid earlier
	auto shipsLabel = new QLabel(tr("Ships: "), ui->toolBar);
	shipsLabel->setContentsMargins(4, 0, 0, 0);
	ui->toolBar->addWidget(shipsLabel);
	_shipClassBox = new ObjectComboBox(ui->toolBar);
	_shipClassBox->setFixedWidth(150);
	_shipClassBox->initForShips();
	ui->toolBar->addWidget(_shipClassBox);
	connect(_shipClassBox, &ObjectComboBox::classSelected, this, &FredView::onShipClassSelected);

	auto propsLabel = new QLabel(tr("Props: "), ui->toolBar);
	propsLabel->setContentsMargins(4, 0, 0, 0);
	ui->toolBar->addWidget(propsLabel);
	_propClassBox = new ObjectComboBox(ui->toolBar);
	_propClassBox->setFixedWidth(150);
	_propClassBox->initForProps();
	ui->toolBar->addWidget(_propClassBox);
	connect(_propClassBox, &ObjectComboBox::classSelected, this, &FredView::onPropClassSelected);

	auto otherLabel = new QLabel(tr("Other: "), ui->toolBar);
	otherLabel->setContentsMargins(4, 0, 0, 0);
	ui->toolBar->addWidget(otherLabel);
	_otherClassBox = new ObjectComboBox(ui->toolBar);
	_otherClassBox->setFixedWidth(150);
	_otherClassBox->initForOther();
	ui->toolBar->addWidget(_otherClassBox);
	connect(_otherClassBox, &ObjectComboBox::classSelected, this, &FredView::onOtherKindSelected);
	updatePlacementTooltips();

	initializeMusicControls();

	initializeContextToolbar();
	initializeTransformBar();

	// Restore per-mode Local preferences and camera speeds from last session.
	{
		QSettings settings;
		// Older settings stored a Local on/off bool per mode; on was Individual, off Group
		auto loadPivot = [&settings](const char* key, const char* oldLocalKey) {
			const int fallback = static_cast<int>(settings.value(oldLocalKey, false).toBool() ? PivotMode::Individual : PivotMode::Group);
			const int v = settings.value(key, fallback).toInt();
			return (v >= 0 && v <= static_cast<int>(PivotMode::Align)) ? static_cast<PivotMode>(v) : PivotMode::Group;
		};
		_tbPivotMove   = loadPivot("FredView/transformPivotMove",   "FredView/transformLocalMove");
		_tbPivotRotate = loadPivot("FredView/transformPivotRotate", "FredView/transformLocalRotate");
		_constraintMove   = std::clamp(settings.value("FredView/constraintMove",   3).toInt(), 0, 5);
		_constraintRotate = std::clamp(settings.value("FredView/constraintRotate", 3).toInt(), 0, 5);
		if (_viewport->Editing_mode == CursorMode::Moving)
			setConstraint(_constraintMove);
		else if (_viewport->Editing_mode == CursorMode::Rotating)
			setConstraint(_constraintRotate);
		_viewport->camera.setPhysicsSpeed(settings.value("FredView/cameraSpeedMove", 1).toInt());
		_viewport->camera.setPhysicsRot(settings.value("FredView/cameraSpeedRot",  25).toInt());
		_lastSavedCameraSpeedMove = _viewport->camera.getPhysicsSpeed();
		_lastSavedCameraSpeedRot  = _viewport->camera.getPhysicsRot();
	}

	connect(fred, &Editor::missionLoaded, this, &FredView::on_mission_loaded);
	connect(fred, &Editor::missionChanged, this, [this]() { _missionModified = true; });
	connect(fred, &Editor::autosaveDue, this, [this](const QString& savePath) {
		Fred_mission_save save;
		save.set_save_format(_missionSaveFormat);
		save.set_always_save_display_names(_viewport->Always_save_display_names);
		save.set_view_pos(_viewport->camera.view_pos);
		save.set_view_orient(_viewport->camera.view_orient);
		save.set_fred_alt_names(Fred_alt_names);
		save.set_fred_callsigns(Fred_callsigns);
		// shown for one interval, so a later successful autosave clears it and a persistent failure shows it again
		if (save.save_autosave_file(savePath.toUtf8().constData()) != 0) {
			statusBar()->showMessage(
				tr("Autosave failed at %1").arg(QDateTime::currentDateTime().toString(QStringLiteral("h:mm:ss AP"))),
				_viewport->autosave_interval_seconds * 1000);
		}
	});
	connect(fred, &Editor::layerListChanged, this, [this]() { _tbLayerComboDirty = true; });
	connect(fred, &Editor::statusMessage, this, [this](const QString& text) { statusBar()->showMessage(text, 5000); });

	// Camera undo: fires from any input source (keyboard, SpaceMouse, future mouse camera)
	// via CameraController::onViewChanged. An idle timer collapses continuous movement
	// (held key, SpaceMouse pan) into a single undo step.
	_cameraIdleTimer = new QTimer(this);
	_cameraIdleTimer->setSingleShot(true);
	_cameraIdleTimer->setInterval(250);

	_viewport->camera.onViewChanged = [this]() {
		if (!_cameraIdleTimer->isActive()) {
			_cameraPosBeforeGesture    = _viewport->camera.view_pos;
			_cameraOrientBeforeGesture = _viewport->camera.view_orient;
		}
		_cameraIdleTimer->start();
	};

	connect(_cameraIdleTimer, &QTimer::timeout, this, [this]() {
		if (vm_vec_cmp(&_viewport->camera.view_pos, &_cameraPosBeforeGesture)
			|| vm_matrix_cmp(&_viewport->camera.view_orient, &_cameraOrientBeforeGesture)) {
			_cameraStack->push(new CameraTransformCommand(
				&_viewport->camera,
				_cameraPosBeforeGesture, _cameraOrientBeforeGesture,
				_viewport->camera.view_pos, _viewport->camera.view_orient));
		}
	});

	// Sets the initial window title
	on_mission_loaded("");

	syncViewOptions();

	connect(this, &FredView::viewIdle, this, &FredView::onUpdateConstrains);
	connect(this, &FredView::viewIdle, this, &FredView::onUpdateEditingMode);
	connect(this, &FredView::viewIdle, this, &FredView::onUpdateViewSpeeds);
	connect(this, &FredView::viewIdle, this, &FredView::onUpdateCameraControlActions);
	connect(this, &FredView::viewIdle, this, &FredView::onUpdateSelectionLock);
	connect(this, &FredView::viewIdle, this, &FredView::onUpdateShipClassBox);
	connect(this, &FredView::viewIdle, this, &FredView::onUpdatePropClassBox);
	connect(this, &FredView::viewIdle, this, &FredView::onUpdateOtherClassBox);
	connect(this, &FredView::viewIdle, this, &FredView::onUpdateEditorActions);
	connect(this, &FredView::viewIdle, this, &FredView::onUpdateWingActionStatus);
	connect(this, &FredView::viewIdle, this, &FredView::onUpdateContextToolbar);
	connect(this, &FredView::viewIdle, this, &FredView::onUpdateTransformBar);
	connect(this,
			&FredView::viewIdle,
			this,
			[this]() { ui->actionZoomSelected->setEnabled(query_valid_object(fred->currentObject)); });
	connect(this, &FredView::viewIdle, this, [this]() { ui->actionOrbitSelected->setChecked(_viewport->camera.getLookatMode()); });
	connect(this,
			&FredView::viewIdle,
			this,
			[this]() { ui->actionRestore_Camera_Pos->setEnabled(_viewport->camera.hasSavedPosition()); });
	connect(this, &FredView::viewIdle, this, [this]() { ui->actionRevert->setEnabled(!saveName.isEmpty()); });
	// Scene Browser dock panel
	_browserPanel = new SceneBrowserPanel(this, _viewport);
	addDockWidget(Qt::LeftDockWidgetArea, _browserPanel);
	enforceSideDockAreas();

	// Keep the Scene Browser toggle action in sync with the dock's visibility
	ui->actionSceneBrowser->setChecked(_browserPanel->isVisible());
	connect(_browserPanel, &QDockWidget::visibilityChanged, this, [this](bool visible) {
		if (!ui || !ui->actionSceneBrowser) {
			return;
		}
		QSignalBlocker blocker(ui->actionSceneBrowser);
		ui->actionSceneBrowser->setChecked(visible);
	});

	// Restore dock/toolbar layout and window geometry from last session.
	// restoreGeometry() must come after restoreState() so that the maximized flag
	// (stored in geometry) wins over whatever size the toolbar restore implied.
	QSettings settings;
	const auto savedState    = settings.value("FredView/mainWindowState").toByteArray();
	const auto savedGeometry = settings.value("FredView/geometry").toByteArray();
	if (!savedState.isEmpty())
		restoreState(savedState);
	if (!savedGeometry.isEmpty())
		restoreGeometry(savedGeometry);
	enforceSideDockAreas();

	// Keep the context bar on its own row below the primary toolbar.
	// restoreState() can otherwise place or hide toolbars based on saved layout.
	removeToolBar(ui->toolBar);
	removeToolBar(ui->contextToolBar);
	addToolBar(Qt::TopToolBarArea, ui->toolBar);
	addToolBarBreak(Qt::TopToolBarArea);
	addToolBar(Qt::TopToolBarArea, ui->contextToolBar);
	ui->toolBar->setVisible(true);
	ui->contextToolBar->setVisible(true);

	// Lock the context toolbar to a fixed height so that adding/removing buttons
	// doesn't resize the viewport. Use the primary toolbar's hint; fall back to 28px.
	_contextToolBar->setFixedHeight(qMax(28, ui->toolBar->sizeHint().height()));
}

void FredView::loadMissionFile(const QString& pathName, int flags) {
	if (!maybePromptToSaveMissionChanges(tr("loading another mission"))) {
		return;
	}

	statusBar()->showMessage(tr("Loading mission %1").arg(pathName));
	try {
		QApplication::setOverrideCursor(QCursor(Qt::WaitCursor));

		// probably good to clear selections in qtFRED too
		fred->clean_up_selections();

		auto pathToLoad = pathName.toStdString();
		const std::string originalPath = pathToLoad;
		if (!(flags & MPF_IS_TEMPLATE) && _viewport->Offer_autosave_recovery)
			fred->maybeUseAutosave(pathToLoad);
		const bool fromAutosave = (pathToLoad != originalPath);

		// A recovered autosave stands in for the mission's own file: keep that as the current
		// file (title, Save target, Recent Files, autosave name) rather than the copy in the
		// autosave folder, and mark it modified since it differs from the file on disk
		fred->loadMission(pathToLoad, flags, fromAutosave ? originalPath : std::string());
		if (fromAutosave) {
			_missionModified = true;
			_recoveredFromAutosave = true; // set after loading: setCurrentFile() clears it
			statusBar()->showMessage(tr("Recovered from autosave. Save to keep the recovered changes."));
		}

		QApplication::restoreOverrideCursor();
		autoRunErrorChecker();
	} catch (const fso::fred::mission_load_error&) {
		QApplication::restoreOverrideCursor();

		QMessageBox::critical(this, tr("Failed loading mission."), tr("Could not parse the mission."));
		statusBar()->clearMessage();
	}
}

void FredView::openLoadMissionDialog() {
	const QString lastDir = fso::fred::util::getLastDir("missions/loadMission", CF_TYPE_MISSIONS);

	QString pathName = QFileDialog::getOpenFileName(this, tr("Load mission"), lastDir, tr("FS2 missions (*.fs2)"));

	if (pathName.isEmpty()) {
		return;
	}

	fso::fred::util::saveLastDir("missions/loadMission", pathName);
	loadMissionFile(pathName.replace('/',DIR_SEPARATOR_CHAR));
}

void FredView::on_actionExit_triggered(bool) {
	close();
}

void FredView::on_actionSave_triggered(bool state) {
	Q_UNUSED(state);
	saveMissionToCurrentPath();
}
void FredView::on_actionSave_As_triggered(bool) {
	saveMissionAs();
}

bool FredView::performPreSaveCheck(int* outFixCount) {
	// Potentials are advisory and intentionally ignored at save time; fix counts
	// report only actual problems (Error/Warning/InternalError).
	auto countNonPotential = [](const SCP_vector<ErrorEntry>& entries) {
		int n = 0;
		for (const auto& e : entries)
			if (e.severity != ErrorSeverity::Potential)
				++n;
		return n;
	};

	// Clamp flags for the pre-save scan: no mutations, no potential issues.
	const bool savedPotential   = _viewport->Error_checker_checks_potential_issues;
	const bool savedCorrections = _viewport->Error_checker_apply_auto_corrections;
	_viewport->Error_checker_checks_potential_issues = false;
	_viewport->Error_checker_apply_auto_corrections  = false;

	// Use the normal error checker dialog in PreSave mode so the error cards are
	// rendered identically to what the designer sees when running it manually.
	dialogs::ErrorCheckerDialog dlg(this, _viewport, dialogs::ErrorCheckerDialog::Mode::PreSave);
	const bool errors = dlg.runCheck(); // returns true when errors were found

	// Restore flags before any further work (including the optional fix run below).
	_viewport->Error_checker_checks_potential_issues = savedPotential;
	_viewport->Error_checker_apply_auto_corrections  = savedCorrections;

	if (!errors)
		return true;

	dlg.exec(); // modal — blocks until the designer clicks a button

	switch (dlg.preSaveAction()) {
	case dialogs::ErrorCheckerDialog::PreSaveAction::Cancel:
		return false;

	case dialogs::ErrorCheckerDialog::PreSaveAction::FixAndSave: {
		const int beforeCount = countNonPotential(dlg.getErrors());

		// Apply auto-corrections to in-memory data before the file is written.
		_viewport->Error_checker_checks_potential_issues = false;
		_viewport->Error_checker_apply_auto_corrections  = true;
		{
			ErrorChecker fixer(_viewport);
			fixer.runFullCheck();
		}
		_viewport->Error_checker_apply_auto_corrections  = savedCorrections;

		// Run a second clean check (no mutations) to see how many issues remain,
		// so we can report to the designer exactly how many were resolved.
		if (outFixCount) {
			_viewport->Error_checker_checks_potential_issues = false;
			ErrorChecker verifier(_viewport);
			verifier.runFullCheck();
			*outFixCount = beforeCount - countNonPotential(verifier.getErrors());
		}

		_viewport->Error_checker_checks_potential_issues = savedPotential;
		return true;
	}

	case dialogs::ErrorCheckerDialog::PreSaveAction::SaveAsIs:
	default:
		return true;
	}
}

bool FredView::saveMissionToCurrentPath() {
	if (saveName.isEmpty())
		return saveMissionAs();

	// A recovered autosave would overwrite the original file, which may be the version the
	// user wanted to keep; confirm once (Save, Run FreeSpace and the unsaved-changes prompt
	// all come through here)
	if (_recoveredFromAutosave) {
		QMessageBox confirm(this);
		confirm.setIcon(QMessageBox::Warning);
		confirm.setWindowTitle(tr("Replace Original Mission"));
		confirm.setText(tr("This mission was recovered from an autosave."));
		confirm.setInformativeText(tr("Saving will replace %1 with the recovered version.")
			.arg(QFileInfo(saveName).fileName()));
		auto* replaceBtn = confirm.addButton(tr("Replace"), QMessageBox::AcceptRole);
		auto* saveAsBtn = confirm.addButton(tr("Save As..."), QMessageBox::ActionRole);
		confirm.addButton(QMessageBox::Cancel);
		confirm.setDefaultButton(QMessageBox::Cancel);
		confirm.exec();
		if (confirm.clickedButton() == saveAsBtn)
			return saveMissionAs();
		if (confirm.clickedButton() != replaceBtn)
			return false;
	}

	int fixCount = -1;
	if (!performPreSaveCheck(&fixCount))
		return false;

	Fred_mission_save save;
	save.set_save_format(_missionSaveFormat);
	save.set_always_save_display_names(_viewport->Always_save_display_names);
	save.set_create_bak_file(_viewport->Create_bak_on_save);
	save.set_view_pos(_viewport->camera.view_pos);
	save.set_view_orient(_viewport->camera.view_orient);
	save.set_fred_alt_names(Fred_alt_names);
	save.set_fred_callsigns(Fred_callsigns);

	if (save.save_mission_file(saveName.replace('/', DIR_SEPARATOR_CHAR).toUtf8().constData()) != 0) {
		QMessageBox::critical(this, tr("Failed saving mission."), tr("An error occurred while saving the mission."));
		return false;
	}
	_missionModified = false;
	_recoveredFromAutosave = false; // the original has been replaced; don't ask again
	setLastSaved(QDateTime::currentDateTime());

	if (fixCount > 0)
		QMessageBox::information(this, tr("Auto-corrections Applied"),
			tr("%n issue(s) were automatically corrected before saving.", "", fixCount));
	else if (fixCount == 0)
		QMessageBox::information(this, tr("No Auto-corrections Applied"),
			tr("No issues could be automatically corrected. The mission was saved with existing errors."));

	// Keep the persistent error checker in sync if it is already open.
	if (_errorCheckerDialog && _errorCheckerDialog->isVisible())
		_errorCheckerDialog->runCheck();

	return true;
}

bool FredView::saveMissionAs() {
	// Run the pre-save check before the file dialog so that cancelling does not
	// leave the designer with a half-chosen save path.
	int fixCount = -1;
	if (!performPreSaveCheck(&fixCount))
		return false;

	const QString lastDir = fso::fred::util::getLastDir("missions/saveMission", CF_TYPE_MISSIONS);
	// Chosen into a local so cancelling leaves the current file (and its Save target) alone.
	QString chosenName = QFileDialog::getSaveFileName(this, tr("Save mission"), lastDir, tr("FS2 missions (*.fs2)"));
	if (chosenName.isEmpty())
		return false;
	if (!chosenName.endsWith(".fs2", Qt::CaseInsensitive))
		chosenName += ".fs2";

	fso::fred::util::saveLastDir("missions/saveMission", chosenName);

	Fred_mission_save save;
	save.set_save_format(_missionSaveFormat);
	save.set_always_save_display_names(_viewport->Always_save_display_names);
	save.set_create_bak_file(_viewport->Create_bak_on_save);
	save.set_view_pos(_viewport->camera.view_pos);
	save.set_view_orient(_viewport->camera.view_orient);
	save.set_fred_alt_names(Fred_alt_names);
	save.set_fred_callsigns(Fred_callsigns);

	chosenName.replace('/', DIR_SEPARATOR_CHAR);
	if (save.save_mission_file(chosenName.toUtf8().constData()) != 0) {
		QMessageBox::critical(this, tr("Failed saving mission."), tr("An error occurred while saving the mission."));
		return false;
	}
	_missionModified = false;
	setLastSaved(QDateTime::currentDateTime());

	// Standard Save As: from here on the window is editing the new file.
	setCurrentFile(chosenName);

	if (fixCount > 0)
		QMessageBox::information(this, tr("Auto-corrections Applied"),
			tr("%n issue(s) were automatically corrected before saving.", "", fixCount));
	else if (fixCount == 0)
		QMessageBox::information(this, tr("No Auto-corrections Applied"),
			tr("No issues could be automatically corrected. The mission was saved with existing errors."));

	// Keep the persistent error checker in sync if it is already open.
	if (_errorCheckerDialog && _errorCheckerDialog->isVisible())
		_errorCheckerDialog->runCheck();

	return true;
}

void FredView::setCurrentFile(const QString& filepath) {
	// A new, loaded or Save As'd mission is no longer a pending autosave recovery
	_recoveredFromAutosave = false;

	const QString filename = filepath.isEmpty() ? tr("Untitled") : QFileInfo(filepath).fileName();

	// The "[*]" is the placeholder for showing the modified state of the window
	setWindowTitle(tr("%1[*]").arg(filename));
	// This will add some additional features on platforms that make use of this information
	setWindowFilePath(filepath);

	// Templates are loaded to edit, not saved back to their original path, so a loaded
	// template has no Save target (Save asks for a name) rather than keeping the previous one.
	if (filepath.isEmpty() || filepath.endsWith(".fst", Qt::CaseInsensitive)) {
		saveName.clear();
	} else {
		saveName = filepath;
	}
	if (!filepath.isEmpty()) {
		addToRecentFiles(filepath);
	}

	// Update autosave path and start/stop timer based on whether we have a named file.
	fred->setCurrentMissionPath(saveName);
	restartAutosaveTimer();
}

void FredView::updatePlacementTooltips() {
	const auto& placement = ControlBindings::instance().placementModifiers();
	ObjectComboBox* const boxes[] = {_shipClassBox, _propClassBox, _otherClassBox};
	for (int kind = 0; kind < NumPlacementKinds; ++kind) {
		if (boxes[kind] != nullptr)
			boxes[kind]->setToolTip(tr("%1 in the viewport to place").arg(ControlBindings::placementText(placement[kind])));
	}
}
void FredView::restartAutosaveTimer() {
	if (!fred || !_viewport)
		return;
	fred->startAutosaveTimer(_viewport->autosave_interval_seconds);
}

void FredView::applyMenuLayout(bool classic) {
	// Both layouts are in FredView.ui and share the same actions, so shortcuts and checked
	// states carry over; this only picks which menus are shown.
	QMenu* const groupedMenus[] = { ui->menuObjects, ui->menuEnvironment, ui->menuMission, ui->menuNarrative, ui->menuTools };
	QMenu* const classicMenus[] = { ui->menuClassicEditors, ui->menuClassicMisc };

	for (auto* menu : groupedMenus) {
		menu->menuAction()->setVisible(!classic);
	}
	for (auto* menu : classicMenus) {
		menu->menuAction()->setVisible(classic);
	}
}

void FredView::saveAsTemplate() {
	// Collect template metadata first
	dialogs::SaveAsTemplateDialog metaDialog(this, getUsername());
	if (metaDialog.exec() != QDialog::Accepted)
		return;

	// Ensure templates subdir exists; use missions dir as fallback default
	const QString defaultTemplatesDir = fso::fred::util::fredDefaultDir(CF_TYPE_MISSIONS) + "/templates";
	QDir().mkpath(defaultTemplatesDir);

	const QString lastTemplatesDir = fso::fred::util::getLastDir("missions/saveTemplate", defaultTemplatesDir);

	QString templateName = QFileDialog::getSaveFileName(this,
		tr("Save As Template"),
		lastTemplatesDir,
		tr("FS2 mission templates (*.fst)"));

	if (templateName.isEmpty())
		return;

	fso::fred::util::saveLastDir("missions/saveTemplate", templateName);

	if (!templateName.endsWith(".fst", Qt::CaseInsensitive))
		templateName += ".fst";

	Fred_mission_save save;
	save.set_always_save_display_names(_viewport->Always_save_display_names);
	save.set_fred_alt_names(Fred_alt_names);
	save.set_fred_callsigns(Fred_callsigns);
	save.set_template_info(metaDialog.templateInfo());

	if (save.save_template_file(templateName.replace('/', DIR_SEPARATOR_CHAR).toUtf8().constData()) != 0)
		QMessageBox::critical(this, tr("Failed saving template."), tr("An error occurred while saving the template."));
}

void FredView::loadTemplate() {
	QString templatesDir = fso::fred::util::fredDefaultDir(CF_TYPE_MISSIONS) + "/templates";
	QDir().mkpath(templatesDir);

	dialogs::TemplateBrowserDialog browser(this, templatesDir);
	if (browser.exec() != QDialog::Accepted)
		return;

	QString templateName = browser.selectedTemplatePath();
	if (templateName.isEmpty())
		return;

	auto result = QMessageBox::question(this,
		tr("Load Template"),
		tr("This will replace all mission data. Continue?"),
		QMessageBox::Yes | QMessageBox::No,
		QMessageBox::No);

	if (result != QMessageBox::Yes)
		return;

	loadMissionFile(templateName.replace('/', DIR_SEPARATOR_CHAR), MPF_IS_TEMPLATE);
}

void FredView::on_actionLoad_Template_triggered(bool) {
	loadTemplate();
}

void FredView::on_actionSave_As_Template_triggered(bool) {
	saveAsTemplate();
}

void FredView::on_actionRevert_triggered(bool) {
	if (saveName.isEmpty()) {
		QMessageBox::information(this, tr("Revert"), tr("Mission has not been saved yet."));
		return;
	}
	auto result = QMessageBox::question(this,
		tr("Revert to Last Save"),
		tr("Discard all changes and reload from disk?"),
		QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
	if (result != QMessageBox::Yes)
		return;
	// Clear modified flag so loadMissionFile doesn't prompt to save again
	_missionModified = false;
	loadMissionFile(saveName);
}

void FredView::on_actionFS2_Open_triggered(bool) {
	_missionSaveFormat = MissionFormat::STANDARD;
}

void FredView::on_actionFS2_Retail_triggered(bool) {
	_missionSaveFormat = MissionFormat::RETAIL;
}

void FredView::on_actionFS2_Compatibility_triggered(bool) {
	_missionSaveFormat = MissionFormat::COMPATIBILITY_MODE;
}

void FredView::on_actionFS1_Mission_triggered(bool) {
	if (!maybePromptToSaveMissionChanges(tr("importing an FS1 mission"))) {
		return;
	}
	// Mark as unmodified so loadMissionFile won't prompt again after import
	_missionModified = false;

	QStringList srcPaths = QFileDialog::getOpenFileNames(this,
		tr("Select FS1 mission(s) to import"),
		fso::fred::util::getLastDir("missions/importFS1Source", QDir::homePath()),
		tr("FreeSpace Missions (*.fsm)"));

	if (srcPaths.isEmpty())
		return;

	fso::fred::util::saveLastDir("missions/importFS1Source", srcPaths.first());

	QString destDir = QFileDialog::getExistingDirectory(this,
		tr("Select destination folder for converted missions"),
		fso::fred::util::getLastDir("missions/importFS1Dest", CF_TYPE_MISSIONS));

	if (destDir.isEmpty())
		return;

	fso::fred::util::saveLastDir("missions/importFS1Dest", destDir);

	QApplication::setOverrideCursor(QCursor(Qt::WaitCursor));

	int successes = 0;
	QString lastDestPath;
	for (const auto& qSrcPath : srcPaths) {
		SCP_string srcPath = qSrcPath.toStdString();
		if (!fred->loadMission(srcPath, MPF_IMPORT_FSM | MPF_FAST_RELOAD))
			continue;

		// Derive output filename: strip directory, replace .fsm with .fs2
		SCP_string filename = srcPath;
		auto slash = filename.find_last_of("/\\");
		if (slash != SCP_string::npos)
			filename = filename.substr(slash + 1);
		auto dot = filename.rfind('.');
		if (dot != SCP_string::npos)
			filename = filename.substr(0, dot);
		filename += ".fs2";

		SCP_string destPath = destDir.toStdString();
		if (!destPath.empty() && destPath.back() != '/' && destPath.back() != '\\')
			destPath += DIR_SEPARATOR_CHAR;
		destPath += filename;

		Fred_mission_save fileSave;
		fileSave.set_save_format(_missionSaveFormat);
		fileSave.set_always_save_display_names(_viewport->Always_save_display_names);
		fileSave.set_create_bak_file(_viewport->Create_bak_on_save);
		fileSave.set_view_pos(_viewport->camera.view_pos);
		fileSave.set_view_orient(_viewport->camera.view_orient);
		fileSave.set_fred_alt_names(Fred_alt_names);
		fileSave.set_fred_callsigns(Fred_callsigns);

		if (fileSave.save_mission_file(destPath.c_str()) == 0) {
			++successes;
			lastDestPath = QString::fromStdString(destPath);
		}
	}

	QApplication::restoreOverrideCursor();

	int numFiles = srcPaths.size();

	if (numFiles > 1) {
		fred->createNewMission();
		QMessageBox::information(this, tr("Import Complete"),
			tr("Imported %1 of %2 mission(s). Check the destination folder to verify results.")
				.arg(successes).arg(numFiles));
	} else if (numFiles == 1) {
		if (successes == 1) {
			loadMissionFile(lastDestPath.replace('/', DIR_SEPARATOR_CHAR));
		} else {
			QMessageBox::warning(this, tr("Import Failed"), tr("Could not import the selected mission."));
		}
	}
}

void FredView::on_actionRun_FreeSpace_2_Open_triggered(bool) {
	if (!saveMissionToCurrentPath())
		return;

	// Try to find the FSO executable next to this one by replacing the editor name
	QFileInfo appInfo(QCoreApplication::applicationFilePath());
	QString dir = appInfo.absolutePath();

	QStringList candidates;

	// Derive a candidate by replacing editor name with fs2_open
	QString derived = appInfo.completeBaseName();
	QString derivedLower = derived.toLower();
	for (const QString& editorName : {QString("qtfred"), QString("fred2_open")}) {
		int idx = derivedLower.indexOf(editorName);
		if (idx != -1) {
			QString candidate = derived;
			candidate.replace(idx, editorName.length(), derived[idx].isUpper() ? "FS2_Open" : "fs2_open");
			candidates << dir + "/" + candidate;
			break;
		}
	}

	// Platform-aware fallback names
#ifdef WIN32
	candidates << dir + "/fs2_open.exe"
	           << dir + "/fs2_open_r.exe";
#else
	candidates << dir + "/fs2_open"
	           << dir + "/fs2_open_r";
#endif

	QString exePath;
	for (const auto& candidate : candidates) {
		if (QFileInfo::exists(candidate)) {
			exePath = candidate;
			break;
		}
	}

	if (exePath.isEmpty()) {
		QMessageBox::warning(this, tr("Run FreeSpace"),
			tr("Could not find the FreeSpace 2 Open executable next to this editor.\n"
			   "Ensure fs2_open is in the same directory as qtfred."));
		return;
	}

	QString args = QString::fromStdString(cmdline_build_string());

	if (!QProcess::startDetached(exePath, args.split(' ', Qt::SkipEmptyParts))) {
		QMessageBox::warning(this, tr("Run FreeSpace"),
			tr("Failed to launch: %1").arg(exePath));
	}
}

void FredView::on_mission_loaded(const std::string& filepath) {
	_cameraStack->clear();

	// Both stacks are empty now (the editor cleared the main stack before
	// teardown), so a preferences change made mid-session can be applied.
	if (_viewport != nullptr) {
		_mainStack->setUndoLimit(_viewport->undo_stack_depth);
		_cameraStack->setUndoLimit(_viewport->undo_stack_depth);
	}

	// Clear browsed head ANIs so the new mission's message scan starts fresh.
	fso::fred::dialogs::MissionEventsDialogModel::clearBrowsedHeadAnis();

	// A freshly loaded or newly created mission has not been saved this session yet.
	setLastSaved(QDateTime());

	if (_errorCheckerDialog) {
		_errorCheckerDialog->clearErrors();
	}

	if (_viewport != nullptr) {
		_viewport->reloadLayersFromMission();
		_tbLayerComboDirty = true;
	}

	setCurrentFile(QString::fromStdString(filepath));

	_missionModified = false;

	if (filepath.empty()) {
		statusBar()->showMessage(tr("Every great mission starts here. No pressure."));
	} else {
		statusBar()->clearMessage();
	}
}

QSurface* FredView::getRenderSurface() {
	return ui->centralWidget->getRenderSurface();
}
void FredView::newMission() {
	if (!maybePromptToSaveMissionChanges(tr("creating a new mission"))) {
		return;
	}

	fred->createNewMission();
}
void FredView::addToRecentFiles(const QString& path) {
	// Templates are not mission files; don't pollute the recent list with them
	if (path.endsWith(".fst", Qt::CaseInsensitive))
		return;

	// Backup files are internal; don't pollute the recent list with them
	if (QFileInfo(path).baseName().compare("Backup", Qt::CaseInsensitive) == 0)
		return;

	// First get the list of existing files
	QSettings settings;
	auto recentFiles = settings.value("FredView/recentFiles").toStringList();

	if (recentFiles.contains(path)) {
		// If this file is already here then remove it since we don't want duplicate entries
		recentFiles.removeAll(path);
	}
	// Add the path to the start
	recentFiles.prepend(path);

	// Only keep the last 8 entries
	while (recentFiles.size() > 8) {
		recentFiles.removeLast();
	}

	settings.setValue("FredView/recentFiles", recentFiles);
	updateRecentFileList();
}

void FredView::updateRecentFileList() {
	QSettings settings;
	auto recentFiles = settings.value("FredView/recentFiles").toStringList();

	if (recentFiles.empty()) {
		// If there are no files, clear the menu and disable it
		ui->menuRe_cent_Files->clear();
		ui->menuRe_cent_Files->setEnabled(false);
	} else {
		// Reset the menu in case there was something there before and enable it
		ui->menuRe_cent_Files->clear();
		ui->menuRe_cent_Files->setEnabled(true);

		// Now add the individual files as actions
		for (auto& path : recentFiles) {
			auto action = new QAction(path, this);
			connect(action, &QAction::triggered, this, &FredView::recentFileOpened);

			ui->menuRe_cent_Files->addAction(action);
		}
	}
}

void FredView::recentFileOpened() {
	auto sender = qobject_cast<QAction*>(QObject::sender());

	Q_ASSERT(sender != nullptr);

	auto path = sender->text();
	loadMissionFile(path);
}
void FredView::syncViewOptions() {
	// Initialize the Show_iff visibility vector after IFF data is loaded
	fredApp->runAfterInit([this]() {
		for (auto i = 0; i < (int)Iff_info.size(); ++i) {
			_viewport->view.Show_iff.push_back(true);
		}
	});

	connectActionToViewSetting(ui->actionShow_Ship_Models, &_viewport->view.Show_ship_models);
	connectActionToViewSetting(ui->actionShow_Outlines, &_viewport->view.Show_outlines);
	connectActionToViewSetting(ui->actionDraw_Outlines_On_Selected_Ships, &_viewport->view.Draw_outlines_on_selected_ships);
	connectActionToViewSetting(ui->actionDraw_Outline_At_Warpin_Position, &_viewport->view.Draw_outline_at_warpin_position);
	connectActionToViewSetting(ui->actionShow_Ship_Info, &_viewport->view.Show_ship_info);
	connectActionToViewSetting(ui->actionShow_Coordinates, &_viewport->view.Show_coordinates);
	connectActionToViewSetting(ui->actionShow_Grid_Positions, &_viewport->view.Show_grid_positions);
	connectActionToViewSetting(ui->actionShow_Distances, &_viewport->view.Show_distances);
	connectActionToViewSetting(ui->actionShow_Model_Paths, &_viewport->view.Show_paths_fred);
	connectActionToViewSetting(ui->actionShow_Model_Dock_Points, &_viewport->view.Show_dock_points);
	connectActionToViewSetting(ui->actionShow_Bay_Paths, &_viewport->view.Show_bay_paths);
	connectActionToViewSetting(ui->actionHighlight_Selectable_Subsystems, &_viewport->view.Highlight_selectable_subsys);

	connectActionToViewSetting(ui->actionShow_Grid, &_viewport->view.Show_grid);
	connectActionToViewSetting(ui->actionShow_Horizon, &_viewport->view.Show_horizon);
	connectActionToViewSetting(ui->actionShow_3D_Compass, &_viewport->view.Show_compass);
	connectActionToViewSetting(ui->actionShow_Camera_Gizmo, &_viewport->view.Show_camera_gizmo);
	connectActionToViewSetting(ui->actionShow_Background, &_viewport->view.Show_stars);

	connectActionToViewSetting(ui->actionLighting_from_Suns, &_viewport->view.Lighting_on);
	connectActionToViewSetting(ui->actionRender_Full_Detail, &_viewport->view.FullDetail);
	// The one Preferences > Graphics setting that is also a View menu toggle. Safe to write directly:
	// nothing has to be pushed into the engine for it (render_frame() reads it each frame), and it
	// cannot fight the Preferences copy -- see the note on GraphicsSettings.
	connectActionToViewSetting(ui->actionEnable_Post_Processing, &_viewport->view.Graphics.enablePostProcessing);

	connectActionToViewSetting(ui->actionShowDistances, &_viewport->view.Show_distances);

	connect(ui->actionVisibility_Layers, &QAction::triggered, this, [this]() { openLayerManagerDialog(); });
}
void FredView::initializeStatusBar() {
	statusBar()->setContentsMargins(8, 1, 8, 1);

	// Object count... non permanent so it sits on the left and expands to fill available space.
	_statusBarObjectCount = new QLabel();
	_statusBarObjectCount->setAlignment(Qt::AlignCenter);
	statusBar()->addWidget(_statusBarObjectCount, 1);

	// Sits just right of the (centered, stretched) object count, near the middle.
	_statusBarLastSaved = new QLabel();
	_statusBarLastSaved->setContentsMargins(16, 0, 0, 0);
	statusBar()->addWidget(_statusBarLastSaved);
	setLastSaved(QDateTime());

	_statusBarViewmode = new QLabel();
	_statusBarViewmode->setContentsMargins(8, 0, 0, 0);
	statusBar()->addPermanentWidget(_statusBarViewmode);

	_statusBarUnitsLabel = new QLabel();
	_statusBarUnitsLabel->setContentsMargins(16, 0, 0, 0);
	statusBar()->addPermanentWidget(_statusBarUnitsLabel);

	// Passive indicator of which undo stack Ctrl+Z currently targets — the
	// main mission stack or a focused dialog's internal stack (named via
	// setupDialogUndo).
	_statusBarUndoScope = new QLabel();
	_statusBarUndoScope->setContentsMargins(16, 0, 0, 0);
	statusBar()->addPermanentWidget(_statusBarUndoScope);

	connect(_undoGroup, &QUndoGroup::activeStackChanged, this, &FredView::updateUndoStatusIndicator);
	updateUndoStatusIndicator();
}

void FredView::updateUndoStatusIndicator()
{
	auto* stack = _undoGroup->activeStack();
	if (stack == nullptr) {
		_statusBarUndoScope->clear();
		return;
	}

	QString scope = (stack == _mainStack) ? tr("Mission") : stack->objectName();
	if (scope.isEmpty())
		scope = tr("Dialog");

	_statusBarUndoScope->setText(tr("Undo: %1").arg(scope));
}

void FredView::setLastSaved(const QDateTime& when) {
	if (!_statusBarLastSaved)
		return;

	if (when.isValid()) {
		_statusBarLastSaved->setText(tr("Last Saved: %1").arg(when.toString(QStringLiteral("MMM d, yyyy h:mm:ss AP"))));
		triggerSaveShine();
	} else {
		_statusBarLastSaved->setText(tr("Last Saved: Never"));
	}
}

void FredView::triggerSaveShine() {
	auto* bar = statusBar();
	if (!bar)
		return;

	auto* overlay = new StatusShineOverlay(bar);
	overlay->setGeometry(bar->rect());
	overlay->show();
	overlay->raise();

	auto* anim = new QVariantAnimation(overlay);
	anim->setStartValue(0.0);
	anim->setEndValue(1.0);
	anim->setDuration(1000);
	anim->setEasingCurve(QEasingCurve::InOutSine);
	connect(anim, &QVariantAnimation::valueChanged, overlay, [overlay](const QVariant& v) {
		overlay->setProgress(v.toReal());
	});
	connect(anim, &QVariantAnimation::finished, overlay, [overlay]() {
		overlay->deleteLater();
	});
	anim->start(QAbstractAnimation::DeleteWhenStopped);
}

// ---------------------------------------------------------------------------
// Music Player controls  (right end of the primary toolbar)
// ---------------------------------------------------------------------------

void FredView::initializeMusicControls() {
	_musicPlayer = new MusicPlayer(this); // its tracks load when the dialog first opens

	// a stretching spacer puts the controls at the right end of the toolbar
	auto* spacer = new QWidget(ui->toolBar);
	spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
	_musicSpacerAction = ui->toolBar->addWidget(spacer);

	// the box is centered in a holder that takes the toolbar's height, so the box never makes
	// the toolbar taller
	auto* holder = new QWidget(ui->toolBar);
	auto* holderLayout = new QVBoxLayout(holder);
	holderLayout->setContentsMargins(0, 0, 0, 0);

	// the controls sit together in a framed box; the theme stylesheets draw its border (#musicControls)
	auto* box = new QFrame(holder);
	box->setObjectName("musicControls");
	box->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
	auto* layout = new QHBoxLayout(box);
	layout->setContentsMargins(3, 2, 3, 2);
	layout->setSpacing(2);
	holderLayout->addWidget(box, 0, Qt::AlignVCenter);

	// opens the dialog; it names the playing track, but stays a fixed-size button whatever it says.
	// The theme stylesheets give it a push-button look (#musicTrackButton).
	_musicTrackButton = new QToolButton(box);
	_musicTrackButton->setObjectName("musicTrackButton");
	_musicTrackButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
	_musicTrackButton->setFixedWidth(160);
	_musicTrackButton->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
	_musicTrackButton->setText(tr("Music Player")); // so its height below is measured with text
	connect(_musicTrackButton, &QToolButton::clicked, this, [this]() { on_actionMusic_Player_triggered(false); });
	layout->addWidget(_musicTrackButton);
	layout->addSpacing(2);

	// the icon buttons are square and as tall as the track button, whatever the toolbar icon size
	const int side = _musicTrackButton->sizeHint().height();
	auto addControl = [this, box, layout, side](QStyle::StandardPixmap sp, const QString& tip, void (MusicPlayer::*handler)()) {
		auto* button = new QToolButton(box);
		bindStandardIcon(button, sp);
		button->setToolTip(tip);
		button->setFixedSize(side, side);
		button->setIconSize(QSize(side - 8, side - 8));
		connect(button, &QToolButton::clicked, _musicPlayer, handler);
		layout->addWidget(button);
		return button;
	};
	_musicPrevButton = addControl(QStyle::SP_MediaSkipBackward, tr("Previous track"), &MusicPlayer::selectPrev);
	_musicPlayButton = addControl(QStyle::SP_MediaPlay, tr("Pause or resume"), &MusicPlayer::togglePause);
	_musicStopButton = addControl(QStyle::SP_MediaStop, tr("Stop"), &MusicPlayer::stop);
	_musicNextButton = addControl(QStyle::SP_MediaSkipForward, tr("Next track"), &MusicPlayer::selectNext);
	_musicBoxAction = ui->toolBar->addWidget(holder);

	connect(_musicPlayer, &MusicPlayer::stateChanged, this, &FredView::updateMusicControls);
	updateMusicControls();
	setMusicToolbarControlsVisible(_viewport->Show_music_toolbar_controls);

	initializeMusicMediaKeys();
}

// The keyboard's media keys work the loaded track like the toolbar does, from any window of the editor while
// it has focus. Like the toolbar, they never start a track. Windows and Linux (X11) deliver these keys to
// the focused app; macOS sends them to its Now Playing app instead, so they do nothing there.
void FredView::initializeMusicMediaKeys() {
	auto addKey = [this](Qt::Key key, auto handler) {
		auto* shortcut = new QShortcut(QKeySequence(key), this);
		shortcut->setContext(Qt::ApplicationShortcut);
		connect(shortcut, &QShortcut::activated, _musicPlayer, handler);
	};
	addKey(Qt::Key_MediaTogglePlayPause, [this]() { _musicPlayer->togglePause(); });
	addKey(Qt::Key_MediaPlay, [this]() {
		if (_musicPlayer->isPaused())
			_musicPlayer->togglePause();
	});
	addKey(Qt::Key_MediaPause, [this]() {
		if (_musicPlayer->isPlaying())
			_musicPlayer->togglePause();
	});
	addKey(Qt::Key_MediaStop, [this]() { _musicPlayer->stop(); });
	// with nothing loaded, Previous / Next would only move the dialog's selection
	addKey(Qt::Key_MediaNext, [this]() {
		if (_musicPlayer->hasStream())
			_musicPlayer->selectNext();
	});
	addKey(Qt::Key_MediaPrevious, [this]() {
		if (_musicPlayer->hasStream())
			_musicPlayer->selectPrev();
	});
}

void FredView::updateMusicControls() {
	const QString track = QString::fromStdString(_musicPlayer->loadedTrack());
	const QString label = track.isEmpty() ? tr("Music Player") : track;
	const int room = _musicTrackButton->width() - 20; // the button's own padding and border
	_musicTrackButton->setText(_musicTrackButton->fontMetrics().elidedText(label, Qt::ElideRight, room));
	_musicTrackButton->setToolTip(track.isEmpty() ? tr("Open the Music Player") : tr("%1\nOpen the Music Player").arg(track));

	// Play turns into Pause while music plays. The toolbar only works on a loaded track: starting
	// one takes the dialog, so with nothing loaded every button is disabled.
	const bool playing = _musicPlayer->isPlaying();
	const bool loaded = _musicPlayer->hasStream();
	setBoundStandardIcon(_musicPlayButton, playing ? QStyle::SP_MediaPause : QStyle::SP_MediaPlay);
	_musicPlayButton->setEnabled(loaded);
	_musicPrevButton->setEnabled(loaded && _musicPlayer->canSelectPrev());
	_musicStopButton->setEnabled(loaded);
	_musicNextButton->setEnabled(loaded && _musicPlayer->canSelectNext());
}

void FredView::setMusicToolbarControlsVisible(bool visible) {
	_musicSpacerAction->setVisible(visible);
	_musicBoxAction->setVisible(visible);

	// with no controls on the toolbar and the dialog closed, nothing could stop the music
	if (!visible && findChild<dialogs::MusicPlayerDialog*>(QString(), Qt::FindDirectChildrenOnly) == nullptr)
		_musicPlayer->stop();
}

// ---------------------------------------------------------------------------
// Context toolbar  (top, below the primary toolbar)
// ---------------------------------------------------------------------------

void FredView::initializeContextToolbar() {
	_contextToolBar = ui->contextToolBar;
	_contextToolBar->setContextMenuPolicy(Qt::PreventContextMenu);
	_contextToolBar->setVisible(true);

	_contextLabel = new QLabel(tr("No Selection"), _contextToolBar);
	_contextLabel->setContentsMargins(6, 0, 8, 0);
	_contextLabel->setMinimumWidth(240);
	_contextToolBar->addWidget(_contextLabel);
	_contextToolBar->addSeparator(); // actions[0]=label widget-action, actions[1]=separator
}

void FredView::onUpdateContextToolbar() {
	const int  curObj   = fred->currentObject;
	const int  numMarked = fred->getNumMarked();
	const bool valid    = query_valid_object(curObj);

	// Environment entity selection is mutually exclusive with objects and gets
	// its own label + editor button.
	const EnvironmentObject env = fred->currentEnvironment;
	if (env != EnvironmentObject::None) {
		QString envLabel;
		if (env == EnvironmentObject::VolumetricNebula) {
			envLabel = tr("Volumetric Nebula");
		} else if (env == EnvironmentObject::AsteroidField) {
			envLabel = tr("Asteroid Field");
		}
		_contextLabel->setText(envLabel);

		if (static_cast<int>(env) == _ctxCachedEnv) return;
		_ctxCachedEnv    = static_cast<int>(env);
		_ctxCachedObj    = -2;  // force a rebuild when we later return to objects
		_ctxCachedMarked = -1;

		auto acts = _contextToolBar->actions();
		while (acts.size() > 2) {
			QAction* a = acts.last();
			_contextToolBar->removeAction(a);
			delete a;
			acts = _contextToolBar->actions();
		}

		if (env == EnvironmentObject::VolumetricNebula) {
			auto* act = new QAction(tr("Edit Volumetric Nebula"), _contextToolBar);
			connect(act, &QAction::triggered, this, &FredView::editVolumetricNebula);
			_contextToolBar->addAction(act);
		} else if (env == EnvironmentObject::AsteroidField) {
			auto* act = new QAction(tr("Edit Asteroid Field"), _contextToolBar);
			connect(act, &QAction::triggered, this, &FredView::editAsteroidField);
			_contextToolBar->addAction(act);
		}
		return;
	}
	_ctxCachedEnv = static_cast<int>(EnvironmentObject::None);
	const int  rawType  = valid ? Objects[curObj].type : -1;
	const bool isShip   = valid && (rawType == OBJ_SHIP || rawType == OBJ_START);
	const int  wingNum  = isShip ? Ships[Objects[curObj].instance].wingnum : -1;
	const bool inWing   = wingNum >= 0 && wingNum < MAX_WINGS;

	// For multi-select, compute common type and shared wing in one pass.
	// OBJ_START is treated as OBJ_SHIP throughout.
	int multiCommonType = -1;
	int multiSharedWing = -1;
	waypoint_list* multiSharedWaypointList = nullptr;
	if (numMarked > 1) {
		int firstType    = -1;
		bool allSameType = true;
		int  sharedWingTmp = -2; // -2 = uninitialized
		bool allSameWing   = true;
		waypoint_list* sharedWpListTmp = nullptr;
		bool firstWpListSet = false;
		bool allSameWpList  = true;
		for (object* p = GET_FIRST(&obj_used_list); p != END_OF_LIST(&obj_used_list); p = GET_NEXT(p)) {
			if (!p->flags[Object::Object_Flags::Marked]) continue;
			int t = (p->type == OBJ_START) ? OBJ_SHIP : p->type;
			if (firstType == -1) {
				firstType = t;
			} else if (t != firstType) {
				allSameType = false;
			}
			if (t == OBJ_SHIP) {
				int w = Ships[p->instance].wingnum;
				if (sharedWingTmp == -2) {
					sharedWingTmp = w;
				} else if (w != sharedWingTmp) {
					allSameWing = false;
				}
			}
			if (t == OBJ_WAYPOINT) {
				waypoint* wp = find_waypoint_with_instance(p->instance);
				waypoint_list* wl = wp ? wp->get_parent_list() : nullptr;
				if (!firstWpListSet) {
					sharedWpListTmp = wl;
					firstWpListSet  = true;
				} else if (wl != sharedWpListTmp) {
					allSameWpList = false;
				}
			}
		}
		if (allSameType && firstType != -1)
			multiCommonType = firstType;
		if (multiCommonType == OBJ_SHIP && allSameWing && sharedWingTmp >= 0 && sharedWingTmp < MAX_WINGS)
			multiSharedWing = sharedWingTmp;
		if (multiCommonType == OBJ_WAYPOINT && allSameWpList && firstWpListSet)
			multiSharedWaypointList = sharedWpListTmp;
	}

	// Unified "effective" selection properties for single and multi
	const int  effectiveType    = (numMarked <= 1) ? ((rawType == OBJ_START) ? OBJ_SHIP : rawType) : multiCommonType;
	const bool effectiveIsShip  = (numMarked <= 1) ? isShip : (multiCommonType == OBJ_SHIP);
	const int  effectiveWingNum = (numMarked <= 1) ? wingNum : multiSharedWing;
	const bool effectiveInWing  = effectiveWingNum >= 0 && effectiveWingNum < MAX_WINGS;

	// Always update label text
	QString label;
	if (!valid && numMarked == 0) {
		label = tr("No Selection");
	} else if (numMarked > 1) {
		int ships = 0, waypoints = 0, jumpNodes = 0, props = 0;
		for (object* p = GET_FIRST(&obj_used_list); p != END_OF_LIST(&obj_used_list); p = GET_NEXT(p)) {
			if (!p->flags[Object::Object_Flags::Marked]) continue;
			if (p->type == OBJ_SHIP || p->type == OBJ_START) ++ships;
			else if (p->type == OBJ_WAYPOINT)  ++waypoints;
			else if (p->type == OBJ_JUMP_NODE) ++jumpNodes;
			else if (p->type == OBJ_PROP)      ++props;
		}
		QStringList parts;
		if (ships     > 0) parts << tr("%n ship(s)",      "", ships);
		if (waypoints > 0) parts << tr("%n waypoint(s)",  "", waypoints);
		if (jumpNodes > 0) parts << tr("%n jump node(s)", "", jumpNodes);
		if (props     > 0) parts << tr("%n prop(s)",      "", props);
		label = parts.join(", ") + tr(" selected");
		if (effectiveInWing)
			label += tr("  |  Wing: %1").arg(QString::fromUtf8(Wings[effectiveWingNum].name));
		if (multiSharedWaypointList != nullptr)
			label += tr("  |  List: %1").arg(QString::fromUtf8(multiSharedWaypointList->get_name()));
	} else if (isShip) {
		int si = Ships[Objects[curObj].instance].ship_info_index;
		label = tr("Ship: %1 [%2]")
			.arg(QString::fromUtf8(object_name(curObj)))
			.arg(QString::fromUtf8(Ship_info[si].name));
		if (inWing)
			label += tr("  |  Wing: %1").arg(QString::fromUtf8(Wings[wingNum].name));
	} else if (rawType == OBJ_WAYPOINT) {
		label = tr("Waypoint: %1").arg(QString::fromUtf8(object_name(curObj)));
		if (fred->cur_waypoint_list)
			label += tr("  |  List: %1").arg(QString::fromUtf8(fred->cur_waypoint_list->get_name()));
	} else if (rawType == OBJ_JUMP_NODE) {
		label = tr("Jump Node: %1").arg(QString::fromUtf8(object_name(curObj)));
	} else if (rawType == OBJ_PROP) {
		label = tr("Prop: %1").arg(QString::fromUtf8(object_name(curObj)));
	} else {
		label = tr("No Selection");
	}
	_contextLabel->setText(label);

	// Only rebuild buttons when effective selection state changes.
	const bool needsRebuild = (curObj                  != _ctxCachedObj                ||
	                           numMarked               != _ctxCachedMarked             ||
	                           effectiveType           != _ctxCachedObjType            ||
	                           effectiveInWing         != _ctxCachedInWing             ||
	                           multiSharedWing         != _ctxCachedSharedWing         ||
	                           multiSharedWaypointList != _ctxCachedSharedWaypointList);
	if (!needsRebuild) return;

	_ctxCachedObj                = curObj;
	_ctxCachedMarked             = numMarked;
	_ctxCachedObjType            = effectiveType;
	_ctxCachedInWing             = effectiveInWing;
	_ctxCachedSharedWing         = multiSharedWing;
	_ctxCachedSharedWaypointList = multiSharedWaypointList;

	// Tear down previous dynamic buttons, deleting them to avoid leaks.
	// Toolbar layout: [0]=label widget-action, [1]=separator, [2..]=dynamic
	auto acts = _contextToolBar->actions();
	while (acts.size() > 2) {
		QAction* a = acts.last();
		_contextToolBar->removeAction(a);
		delete a;
		acts = _contextToolBar->actions();
	}

	auto addBtn = [this](const QString& text, auto slot) {
		auto* act = new QAction(text, _contextToolBar);
		connect(act, &QAction::triggered, this, slot);
		_contextToolBar->addAction(act);
	};

	const bool anythingSelected = valid || numMarked > 0;

	if (effectiveIsShip) {
		if (numMarked <= 1)
			addBtn(tr("Rename"),               &FredView::quickRenameCurrentObject);
		addBtn(tr("Edit Ship"),            &FredView::on_actionShips_triggered);
		if (effectiveInWing) {
			_contextToolBar->addSeparator();
			addBtn(tr("Edit Wing"), &FredView::on_actionWings_triggered);
			auto* selWingAct = new QAction(tr("Select Wing"), _contextToolBar);
			int capturedWing = effectiveWingNum;
			connect(selWingAct, &QAction::triggered, this, [this, capturedWing]() {
				fred->mark_wing(capturedWing);
			});
			_contextToolBar->addAction(selWingAct);
		}
	} else if (effectiveType == OBJ_WAYPOINT) {
		addBtn(tr("Rename"),               &FredView::quickRenameCurrentObject);
		addBtn(tr("Edit Waypoint Path"),   &FredView::on_actionWaypoint_Paths_triggered);
	} else if (effectiveType == OBJ_JUMP_NODE) {
		addBtn(tr("Rename"),               &FredView::quickRenameCurrentObject);
		addBtn(tr("Edit Jump Node"),       &FredView::on_actionJump_Nodes_triggered);
	} else if (effectiveType == OBJ_PROP) {
		if (numMarked <= 1)
			addBtn(tr("Rename"),           &FredView::quickRenameCurrentObject);
		addBtn(tr("Edit Prop"),            &FredView::on_actionProps_triggered);
	} else if (effectiveType == OBJ_COORDINATE_POINT) {
		addBtn(tr("Edit Coordinate Point"),&FredView::on_actionCoordinate_Points_triggered);
	}

	if (anythingSelected) {
		_contextToolBar->addSeparator();
		addBtn(tr("Position/Orientation"), &FredView::on_actionObject_Orientation_triggered);
		if (numMarked <= 1)
			addBtn(tr("Clone"), &FredView::on_actionClone_Marked_Objects_triggered);
		addBtn(tr("Delete"), &FredView::on_actionDelete_triggered);
	}
}

void FredView::quickRenameCurrentObject() {
	const int obj = fred->currentObject;
	if (!query_valid_object(obj)) return;

	const int type = Objects[obj].type;

	// For waypoint paths, rename the whole path (not the individual waypoint point).
	// The path has no single object number, so we pass -1 to RenameObjectCommand and
	// identify it by name.
	if (type == OBJ_WAYPOINT) {
		waypoint_list* wl = find_waypoint_list_with_instance(Objects[obj].instance, nullptr);
		if (!wl) return;
		const QString current = QString::fromUtf8(wl->get_name());
		bool ok = false;
		const QString newName = QInputDialog::getText(
		    this, tr("Rename"), tr("New path name:"), QLineEdit::Normal, current, &ok).trimmed();
		if (!ok || newName.isEmpty() || newName == current) return;
		_mainStack->push(new fso::fred::RenameObjectCommand(
		    -1,
		    current.toUtf8().constData(),
		    newName.toUtf8().constData(),
		    fred));
		return;
	}

	if (type != OBJ_SHIP && type != OBJ_START &&
	    type != OBJ_JUMP_NODE && type != OBJ_PROP) {
		return; // wings use their editor dialog
	}

	const QString current = QString::fromUtf8(object_name(obj));
	bool ok = false;
	const QString newName = QInputDialog::getText(
	    this, tr("Rename"), tr("New name:"), QLineEdit::Normal, current, &ok).trimmed();
	if (!ok || newName.isEmpty() || newName == current) return;

	// QUndoStack::push() calls redo() immediately, which applies the rename.
	_mainStack->push(new fso::fred::RenameObjectCommand(
	    obj,
	    current.toUtf8().constData(),
	    newName.toUtf8().constData(),
	    fred));
}


// ---------------------------------------------------------------------------
// Transform bar  (bottom, above the status bar)
// ---------------------------------------------------------------------------

void FredView::initializeTransformBar() {
	_transformToolBar = ui->transformToolBar;
	_transformToolBar->setContextMenuPolicy(Qt::PreventContextMenu);
	_transformToolBar->setVisible(true);

	// Helper: add a fixed-width spacer widget to the toolbar.
	auto addFixedSpacer = [this](int w) {
		auto* sp = new QWidget(_transformToolBar);
		sp->setFixedWidth(w);
		_transformToolBar->addWidget(sp);
	};

	// ---- Left section: camera move and rotation speed selectors ---------------
	addFixedSpacer(8);

	auto* moveSpeedLabel = new QLabel(tr("Camera Move:"), _transformToolBar);
	moveSpeedLabel->setContentsMargins(0, 0, 4, 0);
	_transformToolBar->addWidget(moveSpeedLabel);

	_transformMoveSpeedCombo = new QComboBox(_transformToolBar);
	_transformMoveSpeedCombo->setFixedWidth(72);
	_transformMoveSpeedCombo->setToolTip(tr("Camera movement speed (mirrors the Speed > Movement menu)"));
	for (int v : {1, 2, 3, 5, 8, 10, 50, 100})
		_transformMoveSpeedCombo->addItem(tr("x%1").arg(v), v);
	_transformToolBar->addWidget(_transformMoveSpeedCombo);
	connect(_transformMoveSpeedCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
		if (!_viewport) return;
		_viewport->camera.setPhysicsSpeed(_transformMoveSpeedCombo->itemData(idx).toInt());
	});

	addFixedSpacer(8);

	auto* rotSpeedLabel = new QLabel(tr("Camera Rot:"), _transformToolBar);
	rotSpeedLabel->setContentsMargins(0, 0, 4, 0);
	_transformToolBar->addWidget(rotSpeedLabel);

	_transformRotSpeedCombo = new QComboBox(_transformToolBar);
	_transformRotSpeedCombo->setFixedWidth(72);
	_transformRotSpeedCombo->setToolTip(tr("Camera rotation speed (mirrors the Speed > Rotation menu)"));
	// Labels match the existing menu (physics_rot / ~2 ≈ displayed multiplier)
	for (auto [label, val] : std::initializer_list<std::pair<const char*, int>>{
			{"x1", 2}, {"x5", 10}, {"x12", 25}, {"x25", 50}, {"x50", 100}})
		_transformRotSpeedCombo->addItem(tr(label), val);
	_transformToolBar->addWidget(_transformRotSpeedCombo);
	connect(_transformRotSpeedCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
		if (!_viewport) return;
		_viewport->camera.setPhysicsRot(_transformRotSpeedCombo->itemData(idx).toInt());
	});

	addFixedSpacer(8);

	// FOV in degrees, the unit of the in-game option and the fov sexps. The basic editor camera
	// has a fixed FOV, so this is only editable while viewing through an object, which uses the
	// in-game FOV. The value lasts for this session only and resets when a mission is loaded.
	auto* fovLabel = new QLabel(tr("FOV:"), _transformToolBar);
	fovLabel->setContentsMargins(0, 0, 4, 0);
	_transformToolBar->addWidget(fovLabel);

	_transformFovSpin = new QDoubleSpinBox(_transformToolBar);
	_transformFovSpin->setDecimals(1);
	_transformFovSpin->setSingleStep(1.0);
	_transformFovSpin->setSuffix(QStringLiteral("°"));
	_transformFovSpin->setRange(fl_degrees(EditorViewport::MinObjectViewFov), fl_degrees(EditorViewport::MaxObjectViewFov));
	_transformFovSpin->setKeyboardTracking(false);
	_transformFovSpin->setFixedWidth(72);
	_transformToolBar->addWidget(_transformFovSpin);
	// Steps apply live; typed values on Enter or focus-out (keyboard tracking is off). The idle
	// sync in onUpdateCameraControlActions() sets the value with signals blocked.
	connect(_transformFovSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double degrees) {
		if (!_viewport) return;
		const float fov = fl_radians(static_cast<float>(degrees));
		if (_viewport->camera.getViewpoint() == 1)
			_viewport->setObjectViewFov(fov);
		else if (_viewport->camera.getViewpoint() == EditorViewport::CutsceneCameraViewpoint)
			_viewport->setCameraFov(fov); // into the selected set-camera-fov
	});
	// Like the transform boxes: Enter hands focus back to the viewport so its keys work again
	connect(_transformFovSpin, &QDoubleSpinBox::editingFinished, this, [this]() {
		if (_transformFovSpin->hasFocus())
			ui->centralWidget->setFocus(Qt::OtherFocusReason);
	});

	// ---- Cutscene camera playback (only while looking through a cutscene camera) ----
	// Plays the selected event's shot. "Starts after" picks the event whose camera it carries
	// on from; automatic works it out from chaining and is-event-true.
	auto addPlaybackWidget = [this](QWidget* w) { _cameraPlaybackActions.append(_transformToolBar->addWidget(w)); };
	{
		auto* sp = new QWidget(_transformToolBar);
		sp->setFixedWidth(12);
		addPlaybackWidget(sp);
	}
	auto* startsAfterLabel = new QLabel(tr("Starts after:"), _transformToolBar);
	startsAfterLabel->setContentsMargins(0, 0, 4, 0);
	addPlaybackWidget(startsAfterLabel);

	_cameraStartsAfterCombo = new QComboBox(_transformToolBar);
	_cameraStartsAfterCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
	_cameraStartsAfterCombo->setToolTip(tr("The event whose camera this event's camera sexps carry on from. "
										   "Automatic follows event chaining and is-event-true; the choice is "
										   "saved with the mission for the editor only."));
	addPlaybackWidget(_cameraStartsAfterCombo);
	connect(_cameraStartsAfterCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int index) {
		_viewport->setCameraStartsAfter(_cameraStartsAfterCombo->itemData(index).toString().toUtf8().constData());
		_cameraStartsAfterKey.clear(); // refill on the next update
		ui->centralWidget->setFocus(Qt::OtherFocusReason);
	});

	auto makePlaybackButton = [this, &addPlaybackWidget](QStyle::StandardPixmap icon, const QString& tip) {
		auto* button = new QToolButton(_transformToolBar);
		bindStandardIcon(button, icon); // white in the dark theme, black in the light one
		button->setToolTip(tip);
		button->setAutoRaise(true);
		button->setFocusPolicy(Qt::NoFocus); // keep the keys on the viewport, which flies the camera
		addPlaybackWidget(button);
		return button;
	};
	_cameraRewindBtn = makePlaybackButton(QStyle::SP_MediaSkipBackward, tr("Go to the start of the event's shot"));
	_cameraPlayBtn = makePlaybackButton(QStyle::SP_MediaPlay, tr("Play the event's shot"));
	_cameraEndBtn = makePlaybackButton(QStyle::SP_MediaSkipForward, tr("Go to the end of the event's shot"));

	_cameraTimeLabel = new QLabel(_transformToolBar);
	_cameraTimeLabel->setContentsMargins(4, 0, 0, 0);
	_cameraTimeLabel->setMinimumWidth(_cameraTimeLabel->fontMetrics().horizontalAdvance(QStringLiteral("00.0 / 00.0 s")));
	addPlaybackWidget(_cameraTimeLabel);

	_cameraPlaybackTimer = new QTimer(this);
	_cameraPlaybackTimer->setInterval(16);
	connect(_cameraPlaybackTimer, &QTimer::timeout, this, [this]() {
		const float dt = static_cast<float>(_cameraPlaybackClock.restart()) / 1000.0f;
		if (!_viewport->advanceCameraPlayback(dt))
			_cameraPlaybackTimer->stop();
		updateCameraPlaybackControls();
	});
	connect(_cameraRewindBtn, &QToolButton::clicked, this, [this]() {
		_cameraPlaybackTimer->stop();
		_viewport->rewindCamera();
		updateCameraPlaybackControls();
	});
	connect(_cameraPlayBtn, &QToolButton::clicked, this, [this]() {
		if (_viewport->cameraPlaying()) {
			_cameraPlaybackTimer->stop();
			_viewport->pauseCamera();
		} else {
			_viewport->playCamera();
			if (_viewport->cameraPlaying()) {
				_cameraPlaybackClock.start();
				_cameraPlaybackTimer->start();
			}
		}
		updateCameraPlaybackControls();
	});
	connect(_cameraEndBtn, &QToolButton::clicked, this, [this]() {
		_cameraPlaybackTimer->stop();
		_viewport->cameraToEnd();
		updateCameraPlaybackControls();
	});
	for (auto* action : _cameraPlaybackActions)
		action->setVisible(false);

	addFixedSpacer(8);

	// ---- Single expanding spacer pushes everything to the right side -------
	auto* leftSpacer = new QWidget(_transformToolBar);
	leftSpacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
	_transformToolBar->addWidget(leftSpacer);

	// ---- IFF / Team selector -----------------------------------------------
	// IFF items are populated lazily in onUpdateTransformBar() once Iff_info is loaded.
	auto* iffLabel = new QLabel(tr("IFF:"), _transformToolBar);
	iffLabel->setContentsMargins(0, 0, 4, 0);
	_transformToolBar->addWidget(iffLabel);

	_transformIffCombo = new QComboBox(_transformToolBar);
	_transformIffCombo->setFixedWidth(130);
	_transformIffCombo->setToolTip(tr("IFF of the selected ship(s). Changes apply to all marked ships."));
	_transformToolBar->addWidget(_transformIffCombo);
	connect(_transformIffCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
		if (idx < 0 || !_viewport) return;
		SCP_vector<fso::fred::ShipIFFChange> changes;
		for (object* p = GET_FIRST(&obj_used_list); p != END_OF_LIST(&obj_used_list); p = GET_NEXT(p)) {
			if (!p->flags[Object::Object_Flags::Marked]) continue;
			if (p->type == OBJ_SHIP || p->type == OBJ_START) {
				changes.push_back({p->signature, Ships[p->instance].team, idx});
				Ships[p->instance].team = idx;
			}
		}
		if (!changes.empty()) {
			_mainStack->push(new fso::fred::ChangeIFFCommand(std::move(changes), fred));
		}
		fred->missionChanged();
	});

	addFixedSpacer(8);

	// ---- Pivot mode: how the other marked objects follow the current one ----
	_transformPivotBtn = new QToolButton(_transformToolBar);
	_transformPivotBtn->setToolButtonStyle(Qt::ToolButtonIconOnly);
	_transformPivotBtn->setPopupMode(QToolButton::InstantPopup);
	_transformPivotBtn->setFixedSize(28, 24);
	_transformPivotBtn->setToolTip(tr("Pivot: how the other marked objects follow the current one (X cycles)\n"
	                                  "Group: they keep formation, orbiting the current object\n"
	                                  "Individual: each moves and turns in place by the same amount\n"
	                                  "Align: each turns to the current object's facing, and typed values set them all to the same value"));
	auto* pivotMenu = new QMenu(_transformPivotBtn);
	auto* pivotGroup = new QActionGroup(pivotMenu);
	struct PivotInfo {
		const char* text;
		const char* icon;
	};
	// in PivotMode order
	static const PivotInfo pivotInfo[] = {
		{QT_TR_NOOP("Group"), "pivotgroup"},
		{QT_TR_NOOP("Individual"), "pivotlocal"},
		{QT_TR_NOOP("Align"), "pivotalign"},
	};
	for (int i = 0; i < 3; ++i) {
		auto* act = pivotMenu->addAction(tr(pivotInfo[i].text));
		act->setCheckable(true);
		pivotGroup->addAction(act);
		bindThemeIcon(act, QString::fromLatin1(pivotInfo[i].icon));
		// The button shows the checked mode's icon; changed also fires when a theme swaps the icon
		connect(act, &QAction::changed, this, [this, act]() {
			if (act->isChecked())
				_transformPivotBtn->setIcon(act->icon());
		});
		connect(act, &QAction::triggered, this, [this, i]() { setPivotMode(static_cast<PivotMode>(i)); });
		_pivotActions[i] = act;
	}
	_transformPivotBtn->setMenu(pivotMenu);
	_transformToolBar->addWidget(_transformPivotBtn);
	// FRED2 bound "Rotate Locally" to X; here it steps through the three modes
	auto* cyclePivot = new QAction(this);
	cyclePivot->setShortcut(QKeySequence(Qt::Key_X));
	addAction(cyclePivot);
	connect(cyclePivot, &QAction::triggered, this, [this]() {
		if (!_viewport || !_transformPivotBtn->isEnabled())
			return;
		setPivotMode(static_cast<PivotMode>((static_cast<int>(_viewport->Pivot_mode) + 1) % 3));
	});

	addFixedSpacer(8);

	// ---- Spin boxes (position or orientation) ------------------------------
	_transformLabel = new QLabel(tr("Pos"), _transformToolBar);
	_transformLabel->setContentsMargins(0, 0, 4, 0);
	_transformLabel->setMinimumWidth(24);
	_transformToolBar->addWidget(_transformLabel);

	auto makeSpinBox = [this](QLabel*& lbl, const QString& axisName, QDoubleSpinBox*& sb, int axis) {
		lbl = new QLabel(axisName, _transformToolBar);
		lbl->setContentsMargins(4, 0, 2, 0);
		_transformToolBar->addWidget(lbl);
		sb = new QDoubleSpinBox(_transformToolBar);
		// Two decimals: positions are floats, which can't hold a third far from the origin (at 65 km
		// the step is about 8 mm), so more would only show noise
		sb->setDecimals(2);
		sb->setRange(-99999.99, 99999.99);
		sb->setFixedWidth(96);
		sb->setKeyboardTracking(false);
		_transformToolBar->addWidget(sb);
		// editingFinished also fires when focus just passes through the box, so it applies only after
		// the user typed in it. Comparing values instead would break typing the shown value to put
		// every marked object on it. textEdited fires for user edits only, never for setValue().
		if (auto* edit = sb->findChild<QLineEdit*>()) {
			connect(edit, &QLineEdit::textEdited, sb, [box = sb]() { box->setProperty("fred_typed", true); });
		}
		connect(sb, &QDoubleSpinBox::editingFinished, this, [this, box = sb, axis]() {
			if (box->property("fred_typed").toBool()) {
				box->setProperty("fred_typed", false);
				onTransformEditingFinished(axis);
			}
			// editingFinished fires on Enter and on focus-out. Only Enter leaves the box
			// focused, and then hand focus back to the viewport so its keys work again;
			// Tab/click-away already moved focus where the user wanted it.
			if (box->hasFocus())
				ui->centralWidget->setFocus(Qt::OtherFocusReason);
		});
		// Arrow steps (buttons, Up/Down, wheel) apply immediately so the object moves as
		// the user clicks. With keyboard tracking off, valueChanged doesn't fire per typed
		// digit, only per step or on commit. The focus check skips the values
		// onUpdateTransformBar() pushes in, which it only ever sets on unfocused boxes.
		// An unchanged apply records no undo step, so Enter re-applying is harmless.
		connect(sb, &QDoubleSpinBox::valueChanged, this, [this, box = sb, axis]() {
			if (box->hasFocus())
				onTransformEditingFinished(axis);
		});
	};

	makeSpinBox(_transformLabelA, tr("X"), _transformA, 0);
	makeSpinBox(_transformLabelB, tr("Y"), _transformB, 1);
	makeSpinBox(_transformLabelC, tr("Z"), _transformC, 2);

	// ---- Object radius (read-only) -----------------------------------------
	addFixedSpacer(8);

	auto* radiusStaticLabel = new QLabel(tr("Radius:"), _transformToolBar);
	radiusStaticLabel->setContentsMargins(0, 0, 4, 0);
	_transformToolBar->addWidget(radiusStaticLabel);

	_transformRadiusLabel = new QLabel(tr("--"), _transformToolBar);
	_transformRadiusLabel->setFixedWidth(64);
	_transformRadiusLabel->setToolTip(tr("Bounding radius of the selected object"));
	_transformToolBar->addWidget(_transformRadiusLabel);

	addFixedSpacer(8);

	// ---- Layer selector ----------------------------------------------------
	auto* layerLabel = new QLabel(tr("Layer:"), _transformToolBar);
	layerLabel->setContentsMargins(0, 0, 4, 0);
	_transformToolBar->addWidget(layerLabel);

	_transformLayerCombo = new QComboBox(_transformToolBar);
	_transformLayerCombo->setFixedWidth(130);
	_transformLayerCombo->setToolTip(tr("Layer of the selected object(s). Choosing a layer moves all marked objects to it."));
	_transformToolBar->addWidget(_transformLayerCombo);
	connect(_transformLayerCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
		if (idx < 0 || !_viewport) return;
		SCP_string layerName = _transformLayerCombo->itemText(idx).toUtf8().constData();
		SCP_vector<fso::fred::ObjectLayerChange> changes;
		for (object* p = GET_FIRST(&obj_used_list); p != END_OF_LIST(&obj_used_list); p = GET_NEXT(p)) {
			if (!p->flags[Object::Object_Flags::Marked]) continue;
			SCP_string before = _viewport->getObjectLayerName(OBJ_INDEX(p));
			if (before != layerName)
				changes.push_back({p->signature, std::move(before), layerName});
		}
		_viewport->moveMarkedObjectsToLayer(layerName, nullptr);
		if (!changes.empty())
			_mainStack->push(new fso::fred::MoveLayerCommand(std::move(changes), _viewport, fred));
		else
			fred->missionChanged();
	});

	addFixedSpacer(12);

	// addToolBar is intentionally NOT called here... added after restoreState() in setEditor().
}

void FredView::onUpdateTransformBar() {
	const int  curObj     = fred->currentObject;
	const int  numMarked  = fred->getNumMarked();
	const bool valid      = query_valid_object(curObj);
	const bool rotateMode = _viewport->Editing_mode == CursorMode::Rotating;
	const bool selectMode = _viewport->Editing_mode == CursorMode::Selecting;

	// Drop a dangling environment selection whose entity no longer exists.
	// Safe here — this runs on idle, not during a paint.
	if (fred->currentEnvironment == EnvironmentObject::VolumetricNebula &&
		!(The_mission.volumetrics.has_value() && The_mission.volumetrics->get_enabled())) {
		fred->clearEnvironment();
	}
	if (fred->currentEnvironment == EnvironmentObject::AsteroidField &&
		Asteroid_field.num_initial_asteroids <= 0) {
		fred->clearEnvironment();
	}

	// Environment position editing. Volumetric: single center. Asteroid: the
	// selected handle (defaults to the field's outer-box center) with per-axis
	// editability — a face handle moves along one axis only.
	const bool volEnv = fred->currentEnvironment == EnvironmentObject::VolumetricNebula &&
		The_mission.volumetrics.has_value();
	vec3d astPos{};
	int astAxes = 0;
	const bool astEnv = fred->currentEnvironment == EnvironmentObject::AsteroidField &&
		_viewport->asteroidSpinboxTarget(&astPos, &astAxes);
	const bool envSelected = volEnv || astEnv;
	const int  rawType    = valid ? Objects[curObj].type : -1;
	const bool isShip     = valid && (rawType == OBJ_SHIP || rawType == OBJ_START);

	// ---- Spin box labels and ranges ----------------------------------------
	if (rotateMode) {
		_transformLabel->setText(tr("Ori"));
		_transformLabelA->setText(tr("H"));
		_transformLabelB->setText(tr("P"));
		_transformLabelC->setText(tr("B"));
		_transformA->setRange(-360.0, 360.0);
		_transformB->setRange(-360.0, 360.0);
		_transformC->setRange(-360.0, 360.0);
	} else {
		_transformLabel->setText(tr("Pos"));
		_transformLabelA->setText(tr("X"));
		_transformLabelB->setText(tr("Y"));
		_transformLabelC->setText(tr("Z"));
		_transformA->setRange(-99999.99, 99999.99);
		_transformB->setRange(-99999.99, 99999.99);
		_transformC->setRange(-99999.99, 99999.99);
	}

	const bool editable = valid && !selectMode;
	// a locked current object (or one docked to a locked ship) can't be moved or turned
	const bool boxesEditable = editable && !Editor::isTransformHeld(curObj);
	_transformA->setEnabled(boxesEditable);
	_transformB->setEnabled(boxesEditable);
	_transformC->setEnabled(boxesEditable);

	if (volEnv) {
		// A volumetric has position but no orientation, so its spinboxes are
		// editable only in Move mode and locked out in Rotate mode. (The IFF and
		// Layer combos below already disable because nothing is object-selected.)
		const bool envMove = _viewport->Editing_mode == CursorMode::Moving;
		_transformA->setEnabled(envMove);
		_transformB->setEnabled(envMove);
		_transformC->setEnabled(envMove);
	} else if (astEnv) {
		// Asteroid handle: editable in Move mode, and only on the axes this
		// handle can move (face handles are single-axis; corners/centers all 3).
		const bool envMove = _viewport->Editing_mode == CursorMode::Moving;
		_transformA->setEnabled(envMove && (astAxes & 0x1));
		_transformB->setEnabled(envMove && (astAxes & 0x2));
		_transformC->setEnabled(envMove && (astAxes & 0x4));
	}

	// ---- Pivot mode: per-mode preference ----
	// When the cursor mode changes, restore the last pivot mode used in that mode.
	const int curModeInt = static_cast<int>(_viewport->Editing_mode);
	if (curModeInt != _tbCachedCursorMode) {
		_tbCachedCursorMode = curModeInt;
		if (_viewport->Editing_mode == CursorMode::Moving)
			_viewport->Pivot_mode = _tbPivotMove;
		else if (_viewport->Editing_mode == CursorMode::Rotating)
			_viewport->Pivot_mode = _tbPivotRotate;
		// Select mode: leave Pivot_mode unchanged
	}
	// checking an action doesn't emit triggered, so this only updates the button
	_pivotActions[static_cast<int>(_viewport->Pivot_mode)]->setChecked(true);
	_transformPivotBtn->setEnabled(editable);

	// ---- IFF combo: populate lazily once Iff_info is loaded by the game tables --
	if (!_tbIffPopulated && !Iff_info.empty()) {
		_tbIffPopulated = true;
		QSignalBlocker bl(_transformIffCombo);
		for (const auto& iff : Iff_info)
			_transformIffCombo->addItem(QString::fromUtf8(iff.iff_name));
	}

	// Find common IFF among marked ships; -1 means mixed or no ship selected.
	int  iffIndex    = -1;
	bool anyShip     = isShip;
	if (numMarked > 1) {
		anyShip = false;
		int firstIff = -2;
		bool allSame = true;
		for (object* p = GET_FIRST(&obj_used_list); p != END_OF_LIST(&obj_used_list); p = GET_NEXT(p)) {
			if (!p->flags[Object::Object_Flags::Marked]) continue;
			if (p->type != OBJ_SHIP && p->type != OBJ_START) continue;
			anyShip = true;
			int team = Ships[p->instance].team;
			if (firstIff == -2) { firstIff = team; }
			else if (team != firstIff) { allSame = false; }
		}
		if (anyShip && allSame && firstIff >= 0) iffIndex = firstIff;
	} else if (isShip) {
		iffIndex = Ships[Objects[curObj].instance].team;
	}
	_transformIffCombo->setEnabled(anyShip);
	{
		QSignalBlocker bl(_transformIffCombo);
		_transformIffCombo->setCurrentIndex(iffIndex);  // -1 = blank for mixed
	}

	// ---- Radius display: object radius for single, selection bounding radius for multi --
	if (valid && numMarked <= 1) {
		_transformRadiusLabel->setText(QString::number(static_cast<double>(Objects[curObj].radius), 'f', 1));
	} else if (numMarked > 1 && obj_used_list.next != nullptr) {
		vec3d center;
		float radius;
		if (get_object_bounds(true, &center, &radius)) {
			_transformRadiusLabel->setText(QString::number(static_cast<double>(radius), 'f', 1));
		} else {
			_transformRadiusLabel->setText(tr("--"));
		}
	} else {
		_transformRadiusLabel->setText(tr("--"));
	}

	// ---- Layer combo -------------------------------------------------------
	// Rebuild contents only when layer structure has changed.
	if (_tbLayerComboDirty) {
		const auto layerNames = _viewport->getLayerNames();
		QSignalBlocker bl(_transformLayerCombo);
		_transformLayerCombo->clear();
		for (const auto& n : layerNames)
			_transformLayerCombo->addItem(QString::fromUtf8(n.c_str()));
		_tbLayerComboDirty = false;
	}

	const bool anySelected = valid || numMarked > 0;
	_transformLayerCombo->setEnabled(anySelected);

	// Find common layer index; -1 = blank for mixed layers.
	int layerIdx = -1;
	if (anySelected) {
		if (numMarked <= 1 && valid) {
			QString ln = QString::fromUtf8(_viewport->getObjectLayerName(curObj).c_str());
			layerIdx = _transformLayerCombo->findText(ln);
		} else if (numMarked > 1) {
			int firstLyr = -2;
			bool allSame = true;
			for (object* p = GET_FIRST(&obj_used_list); p != END_OF_LIST(&obj_used_list); p = GET_NEXT(p)) {
				if (!p->flags[Object::Object_Flags::Marked]) continue;
				int objIdx = static_cast<int>(p - Objects);
				int idx = _transformLayerCombo->findText(
					QString::fromUtf8(_viewport->getObjectLayerName(objIdx).c_str()));
				if (firstLyr == -2) { firstLyr = idx; }
				else if (idx != firstLyr) { allSame = false; break; }
			}
			if (allSame && firstLyr >= 0) layerIdx = firstLyr;
		}
	}
	{
		QSignalBlocker bl(_transformLayerCombo);
		_transformLayerCombo->setCurrentIndex(layerIdx);
	}

	// ---- Spin box values ---------------------------------------------------
	auto setIfUnfocused = [](QDoubleSpinBox* sb, double val) {
		if (!sb->hasFocus()) sb->setValue(val);
	};

	if (envSelected) {
		if (rotateMode) {
			// No orientation; the spinboxes are disabled in this mode — show 0.
			setIfUnfocused(_transformA, 0.0);
			setIfUnfocused(_transformB, 0.0);
			setIfUnfocused(_transformC, 0.0);
		} else if (volEnv) {
			const vec3d& p = The_mission.volumetrics->getPos();
			setIfUnfocused(_transformA, p.xyz.x);
			setIfUnfocused(_transformB, p.xyz.y);
			setIfUnfocused(_transformC, p.xyz.z);
		} else {  // astEnv
			setIfUnfocused(_transformA, astPos.xyz.x);
			setIfUnfocused(_transformB, astPos.xyz.y);
			setIfUnfocused(_transformC, astPos.xyz.z);
		}
		return;
	}

	// Object values (single selection only).
	if (!valid) return;

	if (rotateMode) {
		angles ang{};
		vm_extract_angles_matrix(&ang, &Objects[curObj].orient);
		setIfUnfocused(_transformA, fl_degrees(ang.h));
		setIfUnfocused(_transformB, fl_degrees(ang.p));
		setIfUnfocused(_transformC, fl_degrees(ang.b));
	} else {
		const vec3d& pos = Objects[curObj].pos;
		setIfUnfocused(_transformA, pos.xyz.x);
		setIfUnfocused(_transformB, pos.xyz.y);
		setIfUnfocused(_transformC, pos.xyz.z);
	}
}

void FredView::setPivotMode(PivotMode mode) {
	if (!_viewport)
		return;
	_viewport->Pivot_mode = mode;
	if (_viewport->Editing_mode == CursorMode::Moving)
		_tbPivotMove = mode;
	else if (_viewport->Editing_mode == CursorMode::Rotating)
		_tbPivotRotate = mode;
	_pivotActions[static_cast<int>(mode)]->setChecked(true);
}

void FredView::onTransformEditingFinished(int axis) {
	// Only the axis whose box was edited is applied (X/Y/Z, or heading/pitch/bank). The other two
	// keep each object's real values: lining several ships up on Y leaves their X and Z alone, and
	// the boxes' rounded display never rounds an axis nobody touched.
	if (axis < 0 || axis > 2)
		return;
	const QDoubleSpinBox* boxes[] = {_transformA, _transformB, _transformC};
	const auto value = static_cast<float>(boxes[axis]->value());
	// heading, pitch, bank in box order
	auto angle = [axis](angles& a) -> float& { return axis == 0 ? a.h : (axis == 1 ? a.p : a.b); };

	const int  curObj      = fred->currentObject;

	// Environment entity: move it through the same path as a gizmo drag (no
	// orientation, so nothing to do in Rotate mode). That clamps, syncs an open
	// dialog, and records one undo step, on the dialog's stack if it's open.
	const EnvironmentObject env = fred->currentEnvironment;
	if (env == EnvironmentObject::VolumetricNebula || env == EnvironmentObject::AsteroidField) {
		if (_viewport->Editing_mode != CursorMode::Rotating) {
			// start from where the entity really is and change the edited axis only
			vec3d p = vmd_zero_vector;
			if (env == EnvironmentObject::VolumetricNebula) {
				if (!The_mission.volumetrics.has_value())
					return;
				p = The_mission.volumetrics->getPos();
			} else {
				int axes = 0;
				if (!_viewport->asteroidSpinboxTarget(&p, &axes))
					return;
			}
			p.a1d[axis] = value;
			_viewport->beginEnvEdit(env);
			if (env == EnvironmentObject::VolumetricNebula) {
				_viewport->moveVolumetricTo(p);
				_viewport->commitEnvEdit(tr("Move Volumetric Nebula"));
			} else {
				// Moves the selected asteroid handle. Locked axes keep the handle's
				// current value, so their delta is zero.
				_viewport->applyAsteroidSpinbox(p);
				_viewport->commitEnvEdit(tr("Resize Asteroid Field"));
			}
		}
		return;
	}

	if (!query_valid_object(curObj)) return;
	if (Editor::isTransformHeld(curObj)) {
		fred->reportTransformHeld(curObj);
		return;
	}
	// locked objects, and ships docked to one, stay put
	auto held = [](const object* p) { return Editor::isTransformHeld(OBJ_INDEX(p)); };

	const bool rotateMode  = _viewport->Editing_mode == CursorMode::Rotating;
	const PivotMode pivot  = _viewport->Pivot_mode;
	const int  numMarked   = fred->getNumMarked();
	const bool isMulti     = numMarked > 1;

	// Snapshot before-state for all marked objects.
	SCP_vector<fso::fred::ObjectTransform> transforms;
	for (const object* p = GET_FIRST(&obj_used_list); p != END_OF_LIST(&obj_used_list); p = GET_NEXT(p)) {
		if (!p->flags[Object::Object_Flags::Marked]) continue;
		fso::fred::ObjectTransform t{};
		t.signature    = p->signature;
		t.posBefore    = p->pos;
		t.orientBefore = p->orient;
		transforms.push_back(t);
	}

	if (rotateMode) {
		const float target = fl_radians(value);
		if (isMulti && pivot == PivotMode::Group) {
			// Group: turn curObj, then carry the formation around it exactly as a rotate drag does.
			object* leader = &Objects[curObj];
			const matrix oldOrient = leader->orient;
			angles a{};
			vm_extract_angles_matrix(&a, &oldOrient);
			angle(a) = target;
			vm_angles_2_matrix(&leader->orient, &a);
			// the turn a drag would have made: new = vm_matrix_x_matrix(old, rotmat)
			matrix oldTranspose, rotmat;
			vm_copy_transpose(&oldTranspose, &oldOrient);
			vm_matrix_x_matrix(&rotmat, &oldTranspose, &leader->orient);
			_viewport->follow_leader(leader, leader->pos, oldOrient, rotmat);
		} else if (isMulti && pivot == PivotMode::Individual) {
			// Individual: turn every marked object in place by the change to curObj's angle.
			angles oldAng{};
			vm_extract_angles_matrix(&oldAng, &Objects[curObj].orient);
			const float delta = target - angle(oldAng);
			for (object* p = GET_FIRST(&obj_used_list); p != END_OF_LIST(&obj_used_list); p = GET_NEXT(p)) {
				if (!p->flags[Object::Object_Flags::Marked] || held(p)) continue;
				angles a{};
				vm_extract_angles_matrix(&a, &p->orient);
				angle(a) += delta;
				vm_angles_2_matrix(&p->orient, &a);
			}
		} else if (isMulti) {
			// Align: give every marked object the same angle, each keeping its other two.
			for (object* p = GET_FIRST(&obj_used_list); p != END_OF_LIST(&obj_used_list); p = GET_NEXT(p)) {
				if (!p->flags[Object::Object_Flags::Marked] || held(p)) continue;
				angles a{};
				vm_extract_angles_matrix(&a, &p->orient);
				angle(a) = target;
				vm_angles_2_matrix(&p->orient, &a);
			}
		} else {
			// Single object.
			angles a{};
			vm_extract_angles_matrix(&a, &Objects[curObj].orient);
			angle(a) = target;
			vm_angles_2_matrix(&Objects[curObj].orient, &a);
		}
	} else {
		if (isMulti && pivot != PivotMode::Align) {
			// Group/Individual: shift every marked object along the axis by curObj's change.
			const float delta = value - Objects[curObj].pos.a1d[axis];
			for (object* p = GET_FIRST(&obj_used_list); p != END_OF_LIST(&obj_used_list); p = GET_NEXT(p)) {
				if (!p->flags[Object::Object_Flags::Marked] || held(p)) continue;
				p->pos.a1d[axis] += delta;
			}
		} else if (isMulti) {
			// Align: put every marked object at the same value on this axis.
			for (object* p = GET_FIRST(&obj_used_list); p != END_OF_LIST(&obj_used_list); p = GET_NEXT(p)) {
				if (!p->flags[Object::Object_Flags::Marked] || held(p)) continue;
				p->pos.a1d[axis] = value;
			}
		} else {
			// Single object.
			Objects[curObj].pos.a1d[axis] = value;
		}
	}

	// Capture after-state and discard entries where nothing changed.
	for (auto& t : transforms) {
		const int cur = obj_get_by_signature(t.signature);
		if (cur >= 0) {
			t.posAfter    = Objects[cur].pos;
			t.orientAfter = Objects[cur].orient;
		}
	}
	transforms.erase(std::remove_if(transforms.begin(), transforms.end(),
	    [](const fso::fred::ObjectTransform& t) {
	        return vm_vec_cmp(&t.posBefore, &t.posAfter) == 0 &&
	               vm_matrix_cmp(&t.orientBefore, &t.orientAfter) == 0;
	    }), transforms.end());

	if (!transforms.empty()) {
		_mainStack->push(new fso::fred::MoveObjectsCommand(std::move(transforms), fred, _viewport));
	} else {
		fred->missionChanged();
	}
}

void FredView::updateUI() {
	if (!_viewport) {
		// The following code requires a valid viewport
		return;
	}

	_statusBarUnitsLabel->setText(tr("Units = %1 Meters").arg(_viewport->The_grid->square_size));
	setWindowModified(isMissionModified());

	if (_viewport->camera.getViewpoint() == 1) {
		_statusBarViewmode->setText(tr("Viewpoint: %1").arg(object_name(_viewport->camera.getViewObj())));
	} else if (_viewport->camera.getViewpoint() == EditorViewport::CutsceneCameraViewpoint) {
		_statusBarViewmode->setText(tr("Viewpoint: Cutscene Camera"));
	} else {
		_statusBarViewmode->setText(tr("Viewpoint: Camera"));
	}

	// Mission object counts
	// Guard: obj_used_list.next is nullptr before obj_init() runs; after init an
	// empty list has next == &obj_used_list (sentinel).  Only iterate when ready.
	if (obj_used_list.next != nullptr) {
		int ships = 0, waypoints = 0, jumpNodes = 0;
		for (object* p = GET_FIRST(&obj_used_list); p != END_OF_LIST(&obj_used_list); p = GET_NEXT(p)) {
			if      (p->type == OBJ_SHIP || p->type == OBJ_START) ++ships;
			else if (p->type == OBJ_WAYPOINT)                     ++waypoints;
			else if (p->type == OBJ_JUMP_NODE)                    ++jumpNodes;
		}
		QStringList parts;
		parts << tr("Ships: %1").arg(ships);
		if (waypoints > 0) parts << tr("WPs: %1").arg(waypoints);
		if (jumpNodes > 0) parts << tr("Nodes: %1").arg(jumpNodes);
		_statusBarObjectCount->setText(parts.join(tr("   ")));
	}

	viewIdle();
	ensureViewportFocus();
}
void FredView::ensureViewportFocus() {
	if (QApplication::activeWindow() != this || QApplication::activeModalWidget() != nullptr) {
		return;
	}

	auto* focusedWidget = QApplication::focusWidget();
	if (focusedWidget != nullptr) {
		auto* focusedWindow = focusedWidget->window();
		if (focusedWindow != nullptr && focusedWindow != this) {
			return;
		}

		// Don't steal focus from dock widget children -- the user is intentionally
		// interacting with a panel (search bar, buttons, checkboxes, etc.). In a toolbar only
		// text-entry widgets keep focus, e.g. the transform bar's X/Y/Z spin boxes; this runs
		// every idle tick, so they could never be typed into. A spin box is itself the focus
		// widget (its internal line edit proxies focus to it), so check for both types.
		// Toolbar combos still hand focus back so keys after a pick reach the viewport.
		const bool isTextField = qobject_cast<QLineEdit*>(focusedWidget) != nullptr ||
			qobject_cast<QAbstractSpinBox*>(focusedWidget) != nullptr;
		QWidget* w = focusedWidget;
		while (w != nullptr) {
			if (qobject_cast<QDockWidget*>(w) != nullptr || (isTextField && qobject_cast<QToolBar*>(w) != nullptr)) {
				return;
			}
			w = w->parentWidget();
		}
	}

	if (focusedWidget != ui->centralWidget) {
		ui->centralWidget->setFocus(Qt::OtherFocusReason);
	}
}

void FredView::enforceSideDockAreas()
{
	const auto allowedAreas = Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea;
	for (auto* dock : findChildren<QDockWidget*>()) {
		dock->setAllowedAreas(allowedAreas);

		const auto area = dockWidgetArea(dock);
		if (area == Qt::TopDockWidgetArea || area == Qt::BottomDockWidgetArea || area == Qt::NoDockWidgetArea) {
			addDockWidget(Qt::LeftDockWidgetArea, dock);
		}
	}
}

bool FredView::isMissionModified() const {
	return _missionModified;
}

bool FredView::maybePromptToSaveMissionChanges(const QString& actionDescription) {
	if (!isMissionModified()) {
		return true;
	}

	QMessageBox confirmationDialog(this);
	confirmationDialog.setIcon(QMessageBox::Warning);
	confirmationDialog.setWindowTitle(tr("Unsaved Changes"));
	confirmationDialog.setText(tr("The current mission has unsaved changes."));
	confirmationDialog.setInformativeText(tr("Do you want to save your changes before %1?").arg(actionDescription));
	confirmationDialog.setStandardButtons(QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
	confirmationDialog.setDefaultButton(QMessageBox::Save);
	confirmationDialog.setEscapeButton(QMessageBox::Cancel);

	switch (confirmationDialog.exec()) {
	case QMessageBox::Save:
		return saveMissionToCurrentPath();
	case QMessageBox::Discard:
		return true;
	case QMessageBox::Cancel:
	default:
		return false;
	}
}
void FredView::connectActionToViewSetting(QAction* option, bool* destination) {
	Q_ASSERT(option->isCheckable());

	// Use our view idle function for updating the action status whenever possible
	// TODO: Maybe this could be improved with an event based property system but that would need to be implemented
	connect(this, &FredView::viewIdle, this, [option, destination]() {
		option->setChecked(*destination);
	});

	// then connect the signal to a handler for updating the view setting
	// The pointer should be valid as long as this signal is active since it should be pointing inside the renderer (I hope...)
	connect(option, &QAction::triggered, this, [this, destination](bool value) {
		*destination = value;

		// View settings have changed so we need to update the window
		_viewport->needsUpdate();
		_viewport->saveSettings();
	});
}
void FredView::connectActionToViewSetting(QAction* option, std::vector<bool>* vector, size_t idx) {
	Q_ASSERT(option->isCheckable());

	// Use our view idle function for updating the action status whenever possible
	// TODO: Maybe this could be improved with an event based property system but that would need to be implemented
	connect(this, &FredView::viewIdle, this, [option, vector, idx]() {
		option->setChecked((*vector)[idx]);
		});

	// then connect the signal to a handler for updating the view setting
	// The pointer should be valid as long as this signal is active since it should be pointing inside the renderer (I hope...)
	connect(option, &QAction::triggered, this, [this, vector, idx](bool value) {
		(*vector)[idx] = value;

		// View settings have changed so we need to update the window
		_viewport->needsUpdate();
		});
}

static bool canObjectBeAssignedLayer(int objType) {
	return (objType == OBJ_SHIP) || (objType == OBJ_START) || (objType == OBJ_PROP) ||
	       (objType == OBJ_JUMP_NODE) || (objType == OBJ_WAYPOINT) ||
	       (objType == OBJ_COORDINATE_POINT);
}

void FredView::showContextMenu(int objNum, const QPoint& globalPos) {
	if (!query_valid_object(objNum)) return;
	fred->selectObject(objNum);
	const auto objType = Objects[objNum].type;
	const bool canAssignLayer = canObjectBeAssignedLayer(objType);
	_moveToLayerMenu->menuAction()->setVisible(canAssignLayer);
	if (canAssignLayer)
		populateMoveToLayerMenu(objNum);
	populateSetGroupMenu(_setGroupMenu);

	const bool isShip = (objType == OBJ_SHIP) || (objType == OBJ_START);
	const bool inWing = isShip && Ships[Objects[objNum].instance].wingnum >= 0;
	_editWingAction->setVisible(isShip);
	_editWingAction->setEnabled(inWing);
	_selectWingAction->setVisible(isShip);
	_selectWingAction->setEnabled(inWing);

	SCP_string objName;
	if (fred->getNumMarked() > 1) {
		objName = "Marked Objects";
	} else {
		objName = object_name(objNum);
	}
	_editObjectAction->setText(tr("Edit %1").arg(objName.c_str()));
	_copyNamesAction->setText(markedObjectNames().size() > 1 ? tr("Copy Names") : tr("Copy Name"));
	_editPopup->exec(globalPos);
}

void FredView::showContextMenu(const QPoint& globalPos) {
	auto localPos = ui->centralWidget->mapFromGlobal(globalPos);
	_lastContextMenuLocalPos = localPos;

	auto obj =
		_viewport->select_object(localPos.x() * this->devicePixelRatio(), localPos.y() * this->devicePixelRatio());
	if (obj >= 0) {
		fred->selectObject(obj);
		const auto objType = Objects[obj].type;
		const bool canAssignLayer = canObjectBeAssignedLayer(objType);
		_moveToLayerMenu->menuAction()->setVisible(canAssignLayer);
		if (canAssignLayer) {
			populateMoveToLayerMenu(obj);
		}
		populateSetGroupMenu(_setGroupMenu);

		// Control Edit Wing / Select Wing visibility and enabled state
		const bool isShip = (objType == OBJ_SHIP) || (objType == OBJ_START);
		const bool inWing = isShip && Ships[Objects[obj].instance].wingnum >= 0;
		_editWingAction->setVisible(isShip);
		_editWingAction->setEnabled(inWing);
		_selectWingAction->setVisible(isShip);
		_selectWingAction->setEnabled(inWing);

		// There is an object under the cursor
		SCP_string objName;
		if (fred->getNumMarked() > 1) {
			objName = "Marked Ships";
		} else {
			objName = object_name(obj);
		}

		_editObjectAction->setText(tr("Edit %1").arg(objName.c_str()));
		_copyNamesAction->setText(markedObjectNames().size() > 1 ? tr("Copy Names") : tr("Copy Name"));

		_editPopup->exec(globalPos);
	} else {
		// No object under the cursor. Offer the environment menu when an
		// environment handle is here. Empty space gets the normal menu even with
		// an environment entity selected, as it does with an object selected.
		auto handlePick = _viewport->pick_handle(localPos.x() * this->devicePixelRatio(),
			localPos.y() * this->devicePixelRatio());
		const EnvironmentObject env = _viewport->handleEnvironment(handlePick);
		if (env != EnvironmentObject::None) {
			fred->selectEnvironment(env);
			_viewport->setSelectedHandle(handlePick);
			QMenu menu(this);
			QAction* editAction = nullptr;
			if (env == EnvironmentObject::VolumetricNebula) {
				editAction = menu.addAction(tr("Edit Volumetric Nebula"));
			} else if (env == EnvironmentObject::AsteroidField) {
				editAction = menu.addAction(tr("Edit Asteroid Field"));
			}
			if (editAction != nullptr && menu.exec(globalPos) == editAction) {
				if (env == EnvironmentObject::VolumetricNebula) {
					editVolumetricNebula();
				} else if (env == EnvironmentObject::AsteroidField) {
					editAsteroidField();
				}
			}
			return;
		}

		// Nothing is here...
		_createPropSubmenu->setEnabled(_viewport->cur_prop_index >= 0);
		_viewZoomSelectedAction->setEnabled(query_valid_object(fred->currentObject));
		_viewPopup->exec(globalPos);
	}
}

// keeps a multi-selection that includes the clicked wing or path, so Move to Layer applies to all of it
int FredView::selectForContextMenu(const SCP_vector<int>& members)
{
	bool inSelection = std::any_of(members.begin(), members.end(), [](int objNum) {
		return Objects[objNum].flags[Object::Object_Flags::Marked];
	});
	if (!inSelection) {
		fred->unmark_all();
	}
	for (int objNum : members) {
		fred->markObject(objNum);
	}
	if (members.empty()) {
		return -1;
	}
	fred->selectObject(members.front());
	return members.front();
}

void FredView::showWingContextMenu(int wingIndex, const QPoint& globalPos)
{
	if (wingIndex < 0 || wingIndex >= MAX_WINGS) return;

	SCP_vector<int> members;
	for (int si = 0; si < Wings[wingIndex].wave_count; si++) {
		int shipIdx = Wings[wingIndex].ship_index[si];
		if (shipIdx < 0) continue;
		int objNum = Ships[shipIdx].objnum;
		if (objNum >= 0 && Objects[objNum].type != OBJ_NONE) {
			members.push_back(objNum);
		}
	}
	int firstObjNum = selectForContextMenu(members);

	QString wingName = QString::fromUtf8(Wings[wingIndex].name);

	QMenu menu;

	auto* editAction = menu.addAction(tr("Edit %1").arg(wingName));
	connect(editAction, &QAction::triggered, this, &FredView::on_actionWings_triggered);

	auto* copyWingAction = menu.addAction(tr("Copy Wing Name"));
	connect(copyWingAction, &QAction::triggered, this, [this, wingName]() { copyNamesToClipboard({wingName}); });
	auto* copyShipsAction = menu.addAction(tr("Copy Ship Names"));
	connect(copyShipsAction, &QAction::triggered, this, [this]() { copyNamesToClipboard(markedObjectNames()); });

	menu.addSeparator();

	auto* localLayerMenu = new QMenu(tr("Move to Layer"), &menu);
	if (firstObjNum >= 0)
		populateMoveToLayerMenu(firstObjNum, localLayerMenu);
	menu.addMenu(localLayerMenu);

	auto* localGroupMenu = new QMenu(tr("Set Group"), &menu);
	populateSetGroupMenu(localGroupMenu);
	menu.addMenu(localGroupMenu);

	menu.addSeparator();

	auto* zoomSelAction = menu.addAction(tr("Zoom to Selected"));
	connect(zoomSelAction, &QAction::triggered, this, &FredView::on_actionZoomSelected_triggered);

	auto* zoomExtAction = menu.addAction(tr("Zoom Extents"));
	connect(zoomExtAction, &QAction::triggered, this, &FredView::on_actionZoomExtents_triggered);

	menu.addSeparator();

	auto* deleteAction = menu.addAction(tr("Delete %1").arg(wingName));
	connect(deleteAction, &QAction::triggered, this, [this, wingIndex]() {
		// Capture before the delete, push only if it wasn't canceled at the
		// reference check (first redo() is a no-op either way).
		auto* cmd = new DeleteWingCommand(wingIndex, fred, _viewport);
		if (fred->delete_wing(wingIndex, 0) == 0) {
			_mainStack->push(cmd);
		} else {
			delete cmd;
		}
	});

	menu.exec(globalPos);
}

void FredView::showWaypointPathContextMenu(int pathIndex, const QPoint& globalPos)
{
	if (!SCP_vector_inbounds(Waypoint_lists, pathIndex)) return;
	auto& wl = Waypoint_lists[pathIndex];
	if (wl.get_waypoints().empty()) return;

	SCP_vector<int> members;
	for (const auto& wp : wl.get_waypoints()) {
		int objNum = wp.get_objnum();
		if (objNum >= 0 && Objects[objNum].type != OBJ_NONE) {
			members.push_back(objNum);
		}
	}
	int firstObjNum = selectForContextMenu(members);
	bool othersMarked = fred->getNumMarked() > static_cast<int>(members.size());

	QString pathName = QString::fromUtf8(wl.get_name());

	QMenu menu;

	auto* editAction = menu.addAction(tr("Edit %1").arg(pathName));
	connect(editAction, &QAction::triggered, this, &FredView::on_actionWaypoint_Paths_triggered);

	auto* copyPathAction = menu.addAction(tr("Copy Path Name"));
	connect(copyPathAction, &QAction::triggered, this, [this, pathName]() { copyNamesToClipboard({pathName}); });
	auto* copyPointsAction = menu.addAction(tr("Copy Point Names"));
	connect(copyPointsAction, &QAction::triggered, this, [this, pathIndex]() {
		QStringList names;
		if (SCP_vector_inbounds(Waypoint_lists, pathIndex)) {
			for (const auto& wp : Waypoint_lists[pathIndex].get_waypoints()) {
				if (query_valid_object(wp.get_objnum()))
					names << QString::fromUtf8(object_name(wp.get_objnum())); // Path:N
			}
		}
		copyNamesToClipboard(names);
	});

	menu.addSeparator();

	auto* localLayerMenu = new QMenu(tr("Move to Layer"), &menu);
	if (firstObjNum >= 0)
		populateMoveToLayerMenu(firstObjNum, localLayerMenu);
	menu.addMenu(localLayerMenu);

	auto* localGroupMenu = new QMenu(tr("Set Group"), &menu);
	populateSetGroupMenu(localGroupMenu);
	menu.addMenu(localGroupMenu);

	menu.addSeparator();

	auto* zoomSelAction = menu.addAction(tr("Zoom to Selected"));
	connect(zoomSelAction, &QAction::triggered, this, &FredView::on_actionZoomSelected_triggered);

	auto* zoomExtAction = menu.addAction(tr("Zoom Extents"));
	connect(zoomExtAction, &QAction::triggered, this, &FredView::on_actionZoomExtents_triggered);

	menu.addSeparator();

	auto* deleteAction = menu.addAction(othersMarked ? tr("Delete Selected") : tr("Delete %1").arg(pathName));
	connect(deleteAction, &QAction::triggered, this, [this]() {
		on_actionDelete_triggered(false);
	});

	menu.exec(globalPos);
}

void FredView::initializePopupMenus() {
	_viewPopup = new QMenu(this);

	_viewPopup->addAction(ui->actionShow_Ship_Models);
	_viewPopup->addAction(ui->actionShow_Outlines);
	_viewPopup->addAction(ui->actionShow_Ship_Info);
	_viewPopup->addAction(ui->actionShow_Coordinates);
	_viewPopup->addAction(ui->actionShow_Grid_Positions);
	_viewPopup->addAction(ui->actionShow_Distances);
	_viewPopup->addSeparator();

	_controlModeMenu = new QMenu(tr("Control Mode"), _viewPopup);
	_controlModeCamera = new QAction(tr("Camera"), _controlModeMenu);
	_controlModeCamera->setCheckable(true);
	connect(_controlModeCamera, &QAction::triggered, this, &FredView::on_actionControlModeCamera_triggered);
	_controlModeMenu->addAction(_controlModeCamera);

	_controlModeCurrentShip = new QAction(tr("Current Ship"), _controlModeMenu);
	_controlModeCurrentShip->setCheckable(true);
	connect(_controlModeCurrentShip, &QAction::triggered, this, &FredView::on_actionControlModeCurrentShip_triggered);
	_controlModeMenu->addAction(_controlModeCurrentShip);

	_viewPopup->addMenu(_controlModeMenu);
	_viewPopup->addMenu(ui->menuViewpoint);
	_viewPopup->addSeparator();

	_createSubmenu = new QMenu(tr("Create"), _viewPopup);

	// Rebuilt on every open so a changed menu style preference takes effect.
	_createShipSubmenu = new QMenu(tr("Ship"), _createSubmenu);
	_createShipSubmenu->setStyleSheet("QMenu { menu-scrollable: 1; }");
	connect(_createShipSubmenu, &QMenu::aboutToShow, this, [this]() {
		_createShipSubmenu->clear();
		populateCreateShipSubmenu();
	});
	_createSubmenu->addMenu(_createShipSubmenu);

	_createPropSubmenu = new QMenu(tr("Prop"), _createSubmenu);
	_createPropSubmenu->setStyleSheet("QMenu { menu-scrollable: 1; }");
	connect(_createPropSubmenu, &QMenu::aboutToShow, this, [this]() {
		_createPropSubmenu->clear();
		populateCreatePropSubmenu();
	});
	_createSubmenu->addMenu(_createPropSubmenu);

	auto* createOtherSubmenu = new QMenu(tr("Other"), _createSubmenu);

	auto* createWaypointAction = new QAction(tr("Waypoint"), createOtherSubmenu);
	connect(createWaypointAction, &QAction::triggered, this, [this]() {
		int waypoint_instance = -1;
		if (fred->cur_waypoint != nullptr) {
			waypoint_instance = Objects[fred->cur_waypoint->get_objnum()].instance;
		}
		const int objNum = _viewport->createWaypointAtScreenPos(_lastContextMenuLocalPos.x() * this->devicePixelRatio(),
			_lastContextMenuLocalPos.y() * this->devicePixelRatio(),
			waypoint_instance);
		if (objNum >= 0) {
			_mainStack->push(new fso::fred::CreateObjectCommand(Objects[objNum].pos,
				_viewport->cur_model_index, _viewport->cur_prop_index, waypoint_instance,
				CreateKind::Other, OtherKind::Waypoint, objNum, fred, _viewport)); // first redo() is a no-op
		}
	});
	createOtherSubmenu->addAction(createWaypointAction);

	auto* createJumpNodeAction = new QAction(tr("Jump Node"), createOtherSubmenu);
	connect(createJumpNodeAction, &QAction::triggered, this, [this]() {
		const int objNum = _viewport->createJumpNodeAtScreenPos(_lastContextMenuLocalPos.x() * this->devicePixelRatio(),
			_lastContextMenuLocalPos.y() * this->devicePixelRatio());
		if (objNum >= 0) {
			_mainStack->push(new fso::fred::CreateObjectCommand(Objects[objNum].pos,
				_viewport->cur_model_index, _viewport->cur_prop_index, -1,
				CreateKind::Other, OtherKind::JumpNode, objNum, fred, _viewport)); // first redo() is a no-op
		}
	});
	createOtherSubmenu->addAction(createJumpNodeAction);

	auto* createCoordinatePointAction = new QAction(tr("Coordinate Point"), createOtherSubmenu);
	connect(createCoordinatePointAction, &QAction::triggered, this, [this]() {
		const int objNum = _viewport->createCoordinatePointAtScreenPos(_lastContextMenuLocalPos.x() * this->devicePixelRatio(),
			_lastContextMenuLocalPos.y() * this->devicePixelRatio());
		if (objNum >= 0) {
			_mainStack->push(new fso::fred::CreateObjectCommand(Objects[objNum].pos,
				_viewport->cur_model_index, _viewport->cur_prop_index, -1,
				CreateKind::Other, OtherKind::CoordinatePoint, objNum, fred, _viewport)); // first redo() is a no-op
		}
	});
	createOtherSubmenu->addAction(createCoordinatePointAction);

	_createSubmenu->addMenu(createOtherSubmenu);

	_viewPopup->addMenu(_createSubmenu);
	_viewPopup->addSeparator();

	auto* manageLayersViewAction = new QAction(tr("Manage Layers..."), _viewPopup);
	connect(manageLayersViewAction, &QAction::triggered, this, [this]() { openLayerManagerDialog(); });
	_viewPopup->addAction(manageLayersViewAction);

	_viewPopup->addSeparator();
	_viewZoomSelectedAction = new QAction(tr("Zoom to Selected"), _viewPopup);
	connect(_viewZoomSelectedAction, &QAction::triggered, this, &FredView::on_actionZoomSelected_triggered);
	_viewPopup->addAction(_viewZoomSelectedAction);

	auto* viewZoomExtentsAction = new QAction(tr("Zoom Extents"), _viewPopup);
	connect(viewZoomExtentsAction, &QAction::triggered, this, &FredView::on_actionZoomExtents_triggered);
	_viewPopup->addAction(viewZoomExtentsAction);

	// Begin construction edit popup
	_editPopup = new QMenu(this);

	_editObjectAction = new QAction(tr("Edit !Object!"), _editPopup);
	connect(_editObjectAction, &QAction::triggered, this, &FredView::editObjectTriggered);
	_editPopup->addAction(_editObjectAction);

	_editOrientPositionAction = new QAction(tr("Edit Position and Orientation"), _editPopup);
	connect(_editOrientPositionAction, &QAction::triggered, this, &FredView::orientEditorTriggered);
	_editPopup->addAction(_editOrientPositionAction);

	_editWingAction = new QAction(tr("Edit Wing"), _editPopup);
	connect(_editWingAction, &QAction::triggered, this, &FredView::on_actionWings_triggered);
	_editPopup->addAction(_editWingAction);

	_selectWingAction = new QAction(tr("Select Wing"), _editPopup);
	connect(_selectWingAction, &QAction::triggered, this, [this]() {
		int obj = fred->currentObject;
		if (query_valid_object(obj) && (Objects[obj].type == OBJ_SHIP || Objects[obj].type == OBJ_START)) {
			int wing = Ships[Objects[obj].instance].wingnum;
			if (wing >= 0) {
				fred->mark_wing(wing);
			}
		}
	});
	_editPopup->addAction(_selectWingAction);

	_copyNamesAction = new QAction(tr("Copy Name"), _editPopup);
	connect(_copyNamesAction, &QAction::triggered, this, [this]() { copyNamesToClipboard(markedObjectNames()); });
	_editPopup->addAction(_copyNamesAction);

	_editPopup->addSeparator();
	_moveToLayerMenu = new QMenu(tr("Move to Layer"), _editPopup);
	_moveToLayerMenu->setStyleSheet("QMenu { menu-scrollable: 1; }");
	_editPopup->addMenu(_moveToLayerMenu);
	_setGroupMenu = new QMenu(tr("Set Group"), _editPopup);
	_editPopup->addMenu(_setGroupMenu);

	_editPopup->addSeparator();
	auto* deleteAction = new QAction(tr("Delete"), _editPopup);
	connect(deleteAction, &QAction::triggered, this, &FredView::on_actionDelete_triggered);
	_editPopup->addAction(deleteAction);

	auto* cloneAction = new QAction(tr("Clone"), _editPopup);
	connect(cloneAction, &QAction::triggered, this, &FredView::on_actionClone_Marked_Objects_triggered);
	_editPopup->addAction(cloneAction);

	_editPopup->addSeparator();
	auto* editZoomSelectedAction = new QAction(tr("Zoom to Selected"), _editPopup);
	connect(editZoomSelectedAction, &QAction::triggered, this, &FredView::on_actionZoomSelected_triggered);
	_editPopup->addAction(editZoomSelectedAction);

	auto* editZoomExtentsAction = new QAction(tr("Zoom Extents"), _editPopup);
	connect(editZoomExtentsAction, &QAction::triggered, this, &FredView::on_actionZoomExtents_triggered);
	_editPopup->addAction(editZoomExtentsAction);
}

void FredView::populateCreateShipSubmenu() {
	std::vector<util::SelectMenuEntry> entries;
	for (int i = 0; i < (int)Ship_info.size(); ++i) {
		if (Ship_info[i].flags[Ship::Info_Flags::No_fred]) {
			continue;
		}
		entries.push_back({QString::fromUtf8(Ship_info[i].name), i});
	}
	populateDataListMenu(_createShipSubmenu, entries, _viewport->Data_menu_style, [this](int shipClass) {
		const int objNum = _viewport->createShipAtScreenPos(_lastContextMenuLocalPos.x() * this->devicePixelRatio(),
			_lastContextMenuLocalPos.y() * this->devicePixelRatio(), shipClass);
		if (objNum >= 0) {
			_mainStack->push(new fso::fred::CreateObjectCommand(Objects[objNum].pos,
				shipClass, _viewport->cur_prop_index, -1,
				CreateKind::Ship, _viewport->cur_other_kind, objNum, fred, _viewport)); // first redo() is a no-op
		}
	});
}

void FredView::populateCreatePropSubmenu() {
	std::vector<util::SelectMenuEntry> entries;
	for (int i = 0; i < prop_info_size(); ++i) {
		if (Prop_info[i].flags[Prop::Info_Flags::No_fred]) {
			continue;
		}
		entries.push_back({QString::fromStdString(Prop_info[i].name), i});
	}
	populateDataListMenu(_createPropSubmenu, entries, _viewport->Data_menu_style, [this](int propClass) {
		const int objNum = _viewport->createPropAtScreenPos(_lastContextMenuLocalPos.x() * this->devicePixelRatio(),
			_lastContextMenuLocalPos.y() * this->devicePixelRatio(),
			propClass);
		if (objNum >= 0) {
			_mainStack->push(new fso::fred::CreateObjectCommand(Objects[objNum].pos,
				_viewport->cur_model_index, propClass, -1,
				CreateKind::Prop, _viewport->cur_other_kind, objNum, fred, _viewport)); // first redo() is a no-op
		}
	});
}

QStringList FredView::markedObjectNames() {
	QStringList names;
	for (auto objp = GET_FIRST(&obj_used_list); objp != END_OF_LIST(&obj_used_list); objp = GET_NEXT(objp)) {
		if (objp->flags[Object::Object_Flags::Marked])
			names << QString::fromUtf8(object_name(OBJ_INDEX(objp)));
	}
	return names;
}

void FredView::copyNamesToClipboard(const QStringList& names) {
	if (names.isEmpty())
		return;
	QGuiApplication::clipboard()->setText(names.join(QLatin1Char('\n')));
	fred->statusMessage(names.size() == 1 ? tr("Copied %1").arg(names.first()) : tr("Copied %1 names").arg(names.size()));
}

void FredView::populateSetGroupMenu(QMenu* dest) {
	dest->clear();

	SCP_vector<int> marked;
	for (auto objp = GET_FIRST(&obj_used_list); objp != END_OF_LIST(&obj_used_list); objp = GET_NEXT(objp)) {
		if (objp->flags[Object::Object_Flags::Marked])
			marked.push_back(OBJ_INDEX(objp));
	}
	const auto objs = fso::fred::selectionGroupObjects(marked);
	dest->menuAction()->setEnabled(!objs.empty());
	if (objs.empty())
		return;

	const auto states = fso::fred::selectionGroupStates(objs);
	for (int g = 0; g < fso::fred::NUM_SELECTION_GROUPS; ++g) {
		const int bit = 1 << g;
		const bool all = states[g] == Qt::Checked;
		// a menu can't show a partial check, so say it in the text
		const QString text = states[g] == Qt::PartiallyChecked ? tr("Group %1 (some)").arg(g + 1) : tr("Group %1").arg(g + 1);
		auto* action = dest->addAction(text);
		action->setCheckable(true);
		action->setChecked(all);
		connect(action, &QAction::triggered, this, [this, objs, bit, all]() {
			fso::fred::pushSelectionGroups(objs, all ? 0 : bit, all ? bit : 0, fred, _mainStack);
		});
	}
}

void FredView::populateMoveToLayerMenu(int targetObject, QMenu* targetMenu) {
	QMenu* dest = targetMenu ? targetMenu : _moveToLayerMenu;
	dest->clear();

	const auto layerNames = _viewport->getLayerNames();
	for (const auto& layerName : layerNames) {
		bool visible = true;
		_viewport->getLayerVisibility(layerName, &visible);

		auto* layerAction = new QAction(QString::fromStdString(layerName), dest);
		if (_viewport->getObjectLayerName(targetObject) == layerName) {
			auto font = layerAction->font();
			font.setBold(true);
			layerAction->setFont(font);
		}
		layerAction->setEnabled(visible);

		connect(layerAction, &QAction::triggered, this, [this, layerName, targetObject]() {
			SCP_vector<fso::fred::ObjectLayerChange> changes;
			SCP_string error;
			if (Objects[targetObject].flags[Object::Object_Flags::Marked] && fred->getNumMarked() > 1) {
				for (object* p = GET_FIRST(&obj_used_list); p != END_OF_LIST(&obj_used_list); p = GET_NEXT(p)) {
					if (!p->flags[Object::Object_Flags::Marked]) continue;
					SCP_string before = _viewport->getObjectLayerName(OBJ_INDEX(p));
					if (before != layerName)
						changes.push_back({p->signature, std::move(before), layerName});
				}
				_viewport->moveMarkedObjectsToLayer(layerName, &error);
			} else {
				SCP_string before = _viewport->getObjectLayerName(targetObject);
				if (before != layerName)
					changes.push_back({Objects[targetObject].signature, std::move(before), layerName});
				_viewport->moveObjectToLayer(targetObject, layerName, &error);
			}
			if (!error.empty()) {
				showButtonDialog(DialogType::Error, "Layer Error", error, { DialogButton::Ok });
			} else if (!changes.empty()) {
				_mainStack->push(new fso::fred::MoveLayerCommand(std::move(changes), _viewport, fred));
			}
		});
		dest->addAction(layerAction);
	}

	dest->addSeparator();
	auto* manageAction = dest->addAction(tr("Manage Layers..."));
	connect(manageAction, &QAction::triggered, this, [this]() { openLayerManagerDialog(); });
}

void FredView::openLayerManagerDialog() {
	dialogs::LayerManagerDialog dialog(this, _viewport);
	dialog.exec();
}

void FredView::onUpdateConstrains() {
	ui->actionConstrainX->setChecked(
		_viewport->Constraint.xyz.x && !_viewport->Constraint.xyz.y && !_viewport->Constraint.xyz.z);
	ui->actionConstrainY->setChecked(
		!_viewport->Constraint.xyz.x && _viewport->Constraint.xyz.y && !_viewport->Constraint.xyz.z);
	ui->actionConstrainZ->setChecked(
		!_viewport->Constraint.xyz.x && !_viewport->Constraint.xyz.y && _viewport->Constraint.xyz.z);
	ui->actionConstrainXZ->setChecked(
		_viewport->Constraint.xyz.x && !_viewport->Constraint.xyz.y && _viewport->Constraint.xyz.z);
	ui->actionConstrainXY->setChecked(
		_viewport->Constraint.xyz.x && _viewport->Constraint.xyz.y && !_viewport->Constraint.xyz.z);
	ui->actionConstrainYZ->setChecked(
		!_viewport->Constraint.xyz.x && _viewport->Constraint.xyz.y && _viewport->Constraint.xyz.z);
}
void FredView::setConstraint(int index) {
	// constraint and anticonstraint (the axes it leaves out), in index order
	static const float axes[6][3] = {
		{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f},
		{1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 1.0f},
	};
	if (index < 0 || index > 5)
		return;
	const float* c = axes[index];
	vm_vec_make(&_viewport->Constraint, c[0], c[1], c[2]);
	vm_vec_make(&_viewport->Anticonstraint, 1.0f - c[0], 1.0f - c[1], 1.0f - c[2]);
	_viewport->Single_axis_constraint = index < 3;
	if (_viewport->Editing_mode == CursorMode::Moving)
		_constraintMove = index;
	else if (_viewport->Editing_mode == CursorMode::Rotating)
		_constraintRotate = index;
}
void FredView::on_actionConstrainX_triggered(bool enabled) {
	if (enabled)
		setConstraint(0);
}
void FredView::on_actionConstrainY_triggered(bool enabled) {
	if (enabled)
		setConstraint(1);
}
void FredView::on_actionConstrainZ_triggered(bool enabled) {
	if (enabled)
		setConstraint(2);
}
void FredView::on_actionConstrainXZ_triggered(bool enabled) {
	if (enabled)
		setConstraint(3);
}
void FredView::on_actionConstrainXY_triggered(bool enabled) {
	if (enabled)
		setConstraint(4);
}
void FredView::on_actionConstrainYZ_triggered(bool enabled) {
	if (enabled)
		setConstraint(5);
}
RenderWidget* FredView::getRenderWidget() {
	return ui->centralWidget;
}
void FredView::on_actionSelect_triggered(bool enabled) {
	if (enabled) {
		_viewport->Editing_mode = CursorMode::Selecting;
	}
}
void FredView::on_actionSelectMove_triggered(bool enabled) {
	if (enabled) {
		_viewport->Editing_mode = CursorMode::Moving;
		setConstraint(_constraintMove);
	}
}
void FredView::on_actionSelectRotate_triggered(bool enabled) {
	if (enabled) {
		_viewport->Editing_mode = CursorMode::Rotating;
		setConstraint(_constraintRotate);
	}
}
void FredView::onUpdateEditingMode() {
	ui->actionSelect->setChecked(_viewport->Editing_mode == CursorMode::Selecting);
	ui->actionSelectMove->setChecked(_viewport->Editing_mode == CursorMode::Moving);
	ui->actionSelectRotate->setChecked(_viewport->Editing_mode == CursorMode::Rotating);

	ui->centralWidget->setCursorMode(_viewport->Editing_mode);
}
bool FredView::event(QEvent* event) {
	switch (event->type()) {
	case QEvent::ShortcutOverride: {
		auto* keyEvent = static_cast<QKeyEvent*>(event);
		if (ControlBindings::instance().matches(keyEvent)) {
			event->accept();
			return true;
		}
		return QMainWindow::event(event);
	}
	case QEvent::WindowActivate:
		windowActivated();
		return true;
	case QEvent::WindowDeactivate:
		windowDeactivated();
		return true;
	default:
		return QMainWindow::event(event);
	}
}
bool FredView::eventFilter(QObject* watched, QEvent* event) {
	// Decide, per Ctrl+Z/Y press, whether a focused text editor should keep the key for its own
	// text undo or whether it should fall through to the application-wide mission undo/redo.
	if (event->type() == QEvent::ShortcutOverride) {
		auto* keyEvent = static_cast<QKeyEvent*>(event);
		const bool isUndo = keyEvent->matches(QKeySequence::Undo);
		const bool isRedo = keyEvent->matches(QKeySequence::Redo);
		if (isUndo || isRedo) {
			// Spin boxes and editable combos delegate focus to an internal QLineEdit, so the
			// focus widget is the line edit in all three cases.
			auto* lineEdit = qobject_cast<QLineEdit*>(QApplication::focusWidget());
			if (lineEdit != nullptr) {
				const bool fieldCanHandle = isUndo ? lineEdit->isUndoAvailable() : lineEdit->isRedoAvailable();
				if (!fieldCanHandle) {
					// Field has nothing to undo/redo: swallow the override so Qt activates the
					// application-wide undo/redo action instead of handing the key to the field.
					return true;
				}
				// Otherwise let the field accept the override and undo/redo its own text.
			}
		}
	}
	// Toolbar spin boxes drop their text selection when they lose focus or are disabled. The
	// viewport is a separate native window, so clicking it sends an ActiveWindowFocusReason
	// focus-out, which QLineEdit deliberately leaves selected; the box then looked focused next
	// to whichever box really was.
	if ((event->type() == QEvent::FocusOut || event->type() == QEvent::EnabledChange) && _transformToolBar) {
		auto* spin = qobject_cast<QAbstractSpinBox*>(watched);
		if (!spin && qobject_cast<QLineEdit*>(watched))
			spin = qobject_cast<QAbstractSpinBox*>(watched->parent());
		if (spin && _transformToolBar->isAncestorOf(spin) && (event->type() == QEvent::FocusOut || !spin->isEnabled())) {
			if (auto* edit = spin->findChild<QLineEdit*>())
				edit->deselect();
		}
	}
	return QMainWindow::eventFilter(watched, event);
}
void FredView::changeEvent(QEvent* event) {
	QMainWindow::changeEvent(event);
	// Force menubar repaint when reenabled after a modal dialog closes.
	// Without this, menu items stay grey until the user mouses over them.
	if (event->type() == QEvent::EnabledChange && isEnabled()) {
		menuBar()->update();
	}
	// When the main window regains focus, point undo/redo back at the main stack. This restores
	// main-stack undo after interacting with a modeless dialog that may have changed the active stack.
	if (event->type() == QEvent::ActivationChange && isActiveWindow()) {
		_undoGroup->setActiveStack(_mainStack);
	}
}
void FredView::closeEvent(QCloseEvent* event) {
	QSettings settings;
	settings.setValue("FredView/mainWindowState",      saveState());
	settings.setValue("FredView/geometry",             saveGeometry());
	settings.setValue("FredView/transformPivotMove",   static_cast<int>(_tbPivotMove));
	settings.setValue("FredView/transformPivotRotate", static_cast<int>(_tbPivotRotate));
	settings.setValue("FredView/constraintMove",       _constraintMove);
	settings.setValue("FredView/constraintRotate",     _constraintRotate);
	// Camera speeds are persisted on change in onUpdateViewSpeeds(), so no need to save them here.

	// The campaign editor saves to its own file, so close it first: that asks about unsaved
	// campaign changes, and cancelling there cancels the exit too.
	if (auto* campaignEditor = findChild<dialogs::CampaignEditorDialog*>(QString(), Qt::FindDirectChildrenOnly)) {
		if (!campaignEditor->close()) {
			event->ignore();
			return;
		}
	}

	if (!maybePromptToSaveMissionChanges(tr("closing QtFRED"))) {
		event->ignore();
		return;
	}
	disconnect();
	QMainWindow::closeEvent(event);

	// shutdown() frees the engine data (sexp nodes, models, ship data) before
	// gr_close() destroys this window. Open editor dialogs and undo commands free
	// sexp nodes they own in their destructors, so release them now while that
	// data still exists; otherwise exiting crashes in free_sexp2.  The campaign editor is a
	// QMainWindow rather than a QDialog, and its model clears the campaign globals on the way out.
	for (auto* dialog : findChildren<QDialog*>(QString(), Qt::FindDirectChildrenOnly)) {
		delete dialog;
	}
	for (auto* window : findChildren<QMainWindow*>(QString(), Qt::FindDirectChildrenOnly)) {
		delete window;
	}
	_shipEditorDialog = nullptr;
	_wingEditorDialog = nullptr;
	_propEditorDialog = nullptr;
	for (auto* stack : findChildren<QUndoStack*>()) {
		stack->clear();
	}

	// gr_close() destroys this window, so this must be the last thing we do here
	shutdown();
}
void FredView::windowActivated() {
	_viewport->Cursor_over = -1;

	// Track the last active viewport
	fred->setActiveViewport(_viewport);

	menuBar()->update();
	viewWindowActivated();
}
void FredView::windowDeactivated() {
	_viewport->Cursor_over = -1;
	_viewport->setHoveredHandle({}); // drop the gizmo hover balloon too
	_viewport->needsUpdate();
}
void FredView::on_actionLock_Marked_Objects_triggered(bool  /*enabled*/) {
	fred->lockMarkedObjects();
}
void FredView::on_actionUnlock_All_Objects_triggered(bool  /*enabled*/) {
	fred->unlockAllObjects();
}
// Select All and Invert Selection work on what a click or box could select (see
// EditorViewport::isObjectSelectable). Invert also deselects marked objects outside that.
void FredView::on_actionSelect_All_triggered(bool  /*enabled*/) {
	for (auto objp = GET_FIRST(&obj_used_list); objp != END_OF_LIST(&obj_used_list); objp = GET_NEXT(objp)) {
		if (_viewport->isObjectSelectable(objp))
			fred->markObject(OBJ_INDEX(objp));
	}
}
void FredView::on_actionSelect_None_triggered(bool  /*enabled*/) {
	fred->unmark_all();
	if (fred->currentEnvironment != EnvironmentObject::None)
		fred->clearEnvironment();
}
void FredView::on_actionInvert_Selection_triggered(bool  /*enabled*/) {
	SCP_vector<int> select;
	for (auto objp = GET_FIRST(&obj_used_list); objp != END_OF_LIST(&obj_used_list); objp = GET_NEXT(objp)) {
		if (_viewport->isObjectSelectable(objp) && !objp->flags[Object::Object_Flags::Marked])
			select.push_back(OBJ_INDEX(objp));
	}
	fred->unmark_all();
	for (const int objnum : select)
		fred->markObject(objnum);
}
void FredView::onUpdateViewSpeeds() {
	ui->actionx1->setChecked(_viewport->camera.getPhysicsSpeed() == 1);
	ui->actionx2->setChecked(_viewport->camera.getPhysicsSpeed() == 2);
	ui->actionx3->setChecked(_viewport->camera.getPhysicsSpeed() == 3);
	ui->actionx5->setChecked(_viewport->camera.getPhysicsSpeed() == 5);
	ui->actionx8->setChecked(_viewport->camera.getPhysicsSpeed() == 8);
	ui->actionx10->setChecked(_viewport->camera.getPhysicsSpeed() == 10);
	ui->actionx50->setChecked(_viewport->camera.getPhysicsSpeed() == 50);
	ui->actionx100->setChecked(_viewport->camera.getPhysicsSpeed() == 100);

	ui->actionRotx1->setChecked(_viewport->camera.getPhysicsRot() == 2);
	ui->actionRotx5->setChecked(_viewport->camera.getPhysicsRot() == 10);
	ui->actionRotx12->setChecked(_viewport->camera.getPhysicsRot() == 25);
	ui->actionRotx25->setChecked(_viewport->camera.getPhysicsRot() == 50);
	ui->actionRotx50->setChecked(_viewport->camera.getPhysicsRot() == 100);

	// Keep the bottom-bar combos in sync (covers changes made via keyboard shortcuts or menu).
	if (_transformMoveSpeedCombo) {
		QSignalBlocker bl(_transformMoveSpeedCombo);
		for (int i = 0; i < _transformMoveSpeedCombo->count(); ++i) {
			if (_transformMoveSpeedCombo->itemData(i).toInt() == _viewport->camera.getPhysicsSpeed()) {
				_transformMoveSpeedCombo->setCurrentIndex(i);
				break;
			}
		}
	}
	if (_transformRotSpeedCombo) {
		QSignalBlocker bl(_transformRotSpeedCombo);
		for (int i = 0; i < _transformRotSpeedCombo->count(); ++i) {
			if (_transformRotSpeedCombo->itemData(i).toInt() == _viewport->camera.getPhysicsRot()) {
				_transformRotSpeedCombo->setCurrentIndex(i);
				break;
			}
		}
	}

	// Persist immediately when a speed changes (via toolbar, menu, or keyboard) so the choice
	// survives even an unclean exit. Only writes on an actual change to avoid per-idle churn.
	const int moveSpeed = _viewport->camera.getPhysicsSpeed();
	const int rotSpeed  = _viewport->camera.getPhysicsRot();
	if (moveSpeed != _lastSavedCameraSpeedMove || rotSpeed != _lastSavedCameraSpeedRot) {
		QSettings settings;
		settings.setValue("FredView/cameraSpeedMove", moveSpeed);
		settings.setValue("FredView/cameraSpeedRot",  rotSpeed);
		_lastSavedCameraSpeedMove = moveSpeed;
		_lastSavedCameraSpeedRot  = rotSpeed;
	}
}
void FredView::on_actionx1_triggered(bool enabled) {
	if (enabled) {
		_viewport->camera.setPhysicsSpeed(1);
	}
}
void FredView::on_actionx2_triggered(bool enabled) {
	if (enabled) {
		_viewport->camera.setPhysicsSpeed(2);
	}
}
void FredView::on_actionx3_triggered(bool enabled) {
	if (enabled) {
		_viewport->camera.setPhysicsSpeed(3);
	}
}
void FredView::on_actionx5_triggered(bool enabled) {
	if (enabled) {
		_viewport->camera.setPhysicsSpeed(5);
	}
}
void FredView::on_actionx8_triggered(bool enabled) {
	if (enabled) {
		_viewport->camera.setPhysicsSpeed(8);
	}
}
void FredView::on_actionx10_triggered(bool enabled) {
	if (enabled) {
		_viewport->camera.setPhysicsSpeed(10);
	}
}
void FredView::on_actionx50_triggered(bool enabled) {
	if (enabled) {
		_viewport->camera.setPhysicsSpeed(50);
	}
}
void FredView::on_actionx100_triggered(bool enabled) {
	if (enabled) {
		_viewport->camera.setPhysicsSpeed(100);
	}
}
void FredView::on_actionRotx1_triggered(bool enabled) {
	if (enabled) {
		_viewport->camera.setPhysicsRot(2);
	}
}
void FredView::on_actionRotx5_triggered(bool enabled) {
	if (enabled) {
		_viewport->camera.setPhysicsRot(10);
	}
}
void FredView::on_actionRotx12_triggered(bool enabled) {
	if (enabled) {
		_viewport->camera.setPhysicsRot(25);
	}
}
void FredView::on_actionRotx25_triggered(bool enabled) {
	if (enabled) {
		_viewport->camera.setPhysicsRot(50);
	}
}
void FredView::on_actionRotx50_triggered(bool enabled) {
	if (enabled) {
		_viewport->camera.setPhysicsRot(100);
	}
}
void FredView::onUpdateCameraControlActions() {
	const int viewpoint = _viewport->camera.getViewpoint();
	ui->actionCamera->setChecked(viewpoint == 0);
	ui->actionCurrent_Ship->setChecked(viewpoint == 1);
	ui->actionCutscene_Camera->setChecked(viewpoint == EditorViewport::CutsceneCameraViewpoint);
	ui->actionCutscene_Camera->setEnabled(viewpoint == EditorViewport::CutsceneCameraViewpoint ||
		_viewport->cameraPreview(nullptr));
	ui->actionSet_Camera_From_View->setEnabled(_viewport->canSetCameraFromView());

	// FOV readout: the fixed editor FOV (locked) for the basic camera, the object-view FOV
	// (editable) through an object, and the camera sexps' FOV through a cutscene camera (editable
	// while a set-camera-fov is selected, which it writes). Left alone while focused so typing
	// isn't overwritten, except once there is nothing to edit: then hand focus back to the
	// viewport and lock it (a focused, disabled box would keep its text selected).
	const bool objectView = (viewpoint == 1);
	const bool cameraView = (viewpoint == EditorViewport::CutsceneCameraViewpoint);
	const bool editable = objectView || (cameraView && _viewport->canSetCameraFov());
	if (_transformFovSpin && _transformFovSpin->hasFocus() && !editable)
		ui->centralWidget->setFocus(Qt::OtherFocusReason);
	if (_transformFovSpin && !_transformFovSpin->hasFocus()) {
		_transformFovSpin->setEnabled(editable);
		// A camera sexp can ask for more than the game's FOV option allows
		QSignalBlocker rangeBlocker(_transformFovSpin);
		if (cameraView)
			_transformFovSpin->setRange(1.0, 179.0);
		else
			_transformFovSpin->setRange(fl_degrees(EditorViewport::MinObjectViewFov), fl_degrees(EditorViewport::MaxObjectViewFov));
		if (objectView) {
			_transformFovSpin->setToolTip(tr("Field of view while viewing through an object. Starts at the in-game "
											 "FOV; changes last for this session and reset when a mission is loaded."));
		} else if (cameraView) {
			_transformFovSpin->setToolTip(editable
				? tr("Field of view of the cutscene camera, written into the selected set-camera-fov.")
				: tr("Field of view of the cutscene camera, from the last set-camera-fov (or the in-game FOV). "
					 "Select a set-camera-fov to change it here."));
		} else {
			_transformFovSpin->setToolTip(tr("Field of view of the editor camera (fixed). View through an object "
											 "to use and adjust the in-game FOV."));
		}
		QSignalBlocker blocker(_transformFovSpin);
		// Only rewrite on a real change, so the idle tick doesn't reset the cursor or selection.
		// Through a cutscene camera, the camera's own FOV: viewFov() is capped for rendering, and
		// showing the cap would let one step overwrite a wider set-camera-fov.
		double degrees = fl_degrees(_viewport->viewFov());
		CameraSexpPreview cameraFov;
		if (cameraView && _viewport->cameraPreview(&cameraFov))
			degrees = fl_degrees(cameraFov.shot.fov);
		if (std::abs(_transformFovSpin->value() - degrees) > 0.05)
			_transformFovSpin->setValue(degrees);
	}

	_controlModeCamera->setChecked(_viewport->camera.getControlMode() == 0);
	_controlModeCurrentShip->setChecked(_viewport->camera.getControlMode() == 1);

	updateCameraPlaybackControls();
}

void FredView::updateCameraPlaybackControls() {
	if (_cameraPlayBtn == nullptr)
		return;

	const bool show = _viewport->camera.getViewpoint() == EditorViewport::CutsceneCameraViewpoint;
	if (_cameraPlaybackActions.front()->isVisible() != show) {
		for (auto* action : _cameraPlaybackActions)
			action->setVisible(show);
	}
	_viewport->syncCameraPlayback();
	if (!_viewport->cameraPlaying() && _cameraPlaybackTimer->isActive())
		_cameraPlaybackTimer->stop();
	if (!show)
		return;

	CameraSexpPreview preview;
	_viewport->cameraPreview(&preview);

	// Transport
	const bool playing = _viewport->cameraPlaying();
	// Drawn in the theme's text color; redrawn here each tick, so it follows a theme change too
	_cameraPlayBtn->setIcon(makeThemedIcon(playing ? QStyle::SP_MediaPause : QStyle::SP_MediaPlay,
		qApp->palette().color(QPalette::ButtonText)));
	_cameraPlayBtn->setToolTip(playing ? tr("Pause") : tr("Play the event's shot"));
	const bool moves = preview.duration > 0.0f;
	_cameraPlayBtn->setEnabled(moves);
	_cameraRewindBtn->setEnabled(moves);
	_cameraEndBtn->setEnabled(moves);
	if (_viewport->cameraPlaybackActive()) {
		_cameraTimeLabel->setText(tr("%1 / %2 s").arg(_viewport->cameraPlaybackTime(), 0, 'f', 1).arg(preview.duration, 0, 'f', 1));
	} else {
		_cameraTimeLabel->setText(moves ? tr("%1 s").arg(preview.duration, 0, 'f', 1) : tr("No moves"));
	}

	// Starts after: refilled only when what it lists changes
	const auto events = _viewport->cameraEvents();
	const bool hasEvent = SCP_vector_inbounds(events, preview.eventIndex);
	QString key;
	if (hasEvent) {
		key = QStringLiteral("%1|%2|%3")
				  .arg(preview.eventIndex)
				  .arg(preview.inferredStartsAfter)
				  .arg(QString::fromStdString(events[preview.eventIndex].startsAfter));
		for (const auto& e : events)
			key += QStringLiteral("|%1%2").arg(QString::fromStdString(e.name), e.hasCameraSexps ? QStringLiteral("*") : QString());
	}
	if (key == _cameraStartsAfterKey)
		return;
	_cameraStartsAfterKey = key;

	QSignalBlocker blocker(_cameraStartsAfterCombo);
	_cameraStartsAfterCombo->clear();
	_cameraStartsAfterCombo->setEnabled(hasEvent);
	if (!hasEvent) {
		_cameraStartsAfterCombo->addItem(tr("New camera"));
		return;
	}

	const auto eventName = [&events](int i) { return QString::fromStdString(events[i].name); };
	_cameraStartsAfterCombo->addItem(preview.inferredStartsAfter >= 0
			? tr("Automatic (%1)").arg(eventName(preview.inferredStartsAfter))
			: tr("Automatic (new camera)"),
		QString());
	_cameraStartsAfterCombo->addItem(tr("New camera"), QString::fromLatin1(SEXP_NONE_STRING));
	for (int i = 0; i < static_cast<int>(events.size()); ++i) {
		if (i != preview.eventIndex && events[i].hasCameraSexps)
			_cameraStartsAfterCombo->addItem(eventName(i), eventName(i));
	}

	const QString chosen = QString::fromStdString(events[preview.eventIndex].startsAfter);
	int current = 0;
	for (int i = 0; i < _cameraStartsAfterCombo->count(); ++i) {
		if (!chosen.isEmpty() && _cameraStartsAfterCombo->itemData(i).toString().compare(chosen, Qt::CaseInsensitive) == 0) {
			current = i;
			break;
		}
	}
	if (!chosen.isEmpty() && current == 0) {
		// The chosen event is gone or has no camera sexps: say so, and play from automatic
		_cameraStartsAfterCombo->addItem(tr("%1 (missing)").arg(chosen), chosen);
		current = _cameraStartsAfterCombo->count() - 1;
	}
	_cameraStartsAfterCombo->setCurrentIndex(current);
}
void FredView::on_actionCamera_triggered(bool enabled) {
	if (enabled) {
		_viewport->camera.setViewpoint(0);

		_viewport->needsUpdate();
	}
}
void FredView::on_actionCurrent_Ship_triggered(bool enabled) {
	if (enabled) {
		_viewport->camera.setViewpoint(1);
		_viewport->camera.setViewObj(fred->currentObject);

		_viewport->needsUpdate();
	}
}
void FredView::on_actionCutscene_Camera_triggered(bool enabled) {
	// Only offered while a camera sexp is selected in a sexp tree
	_viewport->camera.setViewpoint((enabled && _viewport->cameraPreview(nullptr)) ? EditorViewport::CutsceneCameraViewpoint : 0);
	_viewport->needsUpdate();
}
void FredView::on_actionSet_Camera_From_View_triggered(bool) {
	_viewport->setCameraFromView();
}
void FredView::on_actionToggle_Viewpoint_triggered(bool) {
	// Cycle editor camera (0) -> current ship (1) -> cutscene camera (2) -> editor camera,
	// skipping the ones there is nothing to look through for.
	const bool shipView = query_valid_object(fred->currentObject);
	const bool cutsceneView = _viewport->cameraPreview(nullptr);
	int next = 0;
	switch (_viewport->camera.getViewpoint()) {
	case 0:
		next = shipView ? 1 : (cutsceneView ? EditorViewport::CutsceneCameraViewpoint : 0);
		break;
	case 1:
		next = cutsceneView ? EditorViewport::CutsceneCameraViewpoint : 0;
		break;
	default:
		next = 0;
		break;
	}
	_viewport->camera.setViewpoint(next);
	if (next == 1)
		_viewport->camera.setViewObj(fred->currentObject);
	_viewport->needsUpdate();
}
void FredView::on_actionControlModeCamera_triggered(bool enabled) {
	if (enabled) {
		_viewport->camera.setControlMode(0);
	}
}
void FredView::on_actionControlModeCurrentShip_triggered(bool enabled) {
	if (enabled) {
		_viewport->camera.setControlMode(1);
	}
}

void FredView::keyPressEvent(QKeyEvent* event) {
	if (_inKeyPressHandler) {
		return;
	}
	_inKeyPressHandler = true;

	qGuiApp->sendEvent(ui->centralWidget, event);

	_inKeyPressHandler = false;
}
void FredView::keyReleaseEvent(QKeyEvent* event) {
	if (_inKeyReleaseHandler) {
		return;
	}
	_inKeyReleaseHandler = true;

	qGuiApp->sendEvent(ui->centralWidget, event);

	_inKeyReleaseHandler = false;
}
namespace {
// Opens a single instance of a dialog parented to `parent`, wired for
// delete-on-close.  If an instance is already open, it is raised and focused
// rather than creating a second one.  Returns the newly-created dialog, or
// nullptr if an existing instance was reused (so callers can do extra one-time
// setup only on first open).
//
// Single-instance is also required by the undo system: two open copies of the
// same modeless editor would let their apply-undo commands interleave on the
// main stack, so whichever is OK'd last would silently clobber the other.
//
// Any constructor arguments beyond the viewport (e.g. the FredView* that
// VariableDialog needs for undo-group access) are forwarded after `viewport`.
template <typename DialogT, typename... Args>
DialogT* showSingleInstanceDialog(FredView* parent, EditorViewport* viewport, Args&&... args) {
	if (auto* existing = parent->findChild<DialogT*>(QString(), Qt::FindDirectChildrenOnly)) {
		existing->raise();
		existing->activateWindow();
		return nullptr;
	}
	auto* dialog = new DialogT(parent, viewport, std::forward<Args>(args)...);
	dialog->setAttribute(Qt::WA_DeleteOnClose);
	dialog->show();
	return dialog;
}
} // namespace

void FredView::on_actionMission_Events_triggered(bool) {
	showSingleInstanceDialog<dialogs::MissionEventsDialog>(this, _viewport);
}
// Opens a single-instance dialog, or brings the open one forward, and returns it.
template <typename DialogT>
static DialogT* openOrRaiseDialog(FredView* parent, EditorViewport* viewport) {
	if (auto* existing = parent->findChild<DialogT*>(QString(), Qt::FindDirectChildrenOnly)) {
		existing->raise();
		existing->activateWindow();
		return existing;
	}
	return showSingleInstanceDialog<DialogT>(parent, viewport);
}

void FredView::showErrorTarget(const ErrorTarget& target) {
	switch (target.kind) {
	case ErrorTarget::Kind::Event:
		if (auto* events = openOrRaiseDialog<dialogs::MissionEventsDialog>(this, _viewport))
			events->focusEvent(target.name, target.index);
		break;

	case ErrorTarget::Kind::Goal:
		if (auto* goals = openOrRaiseDialog<dialogs::MissionGoalsDialog>(this, _viewport))
			goals->focusGoal(target.name, target.index);
		break;

	case ErrorTarget::Kind::Object: {
		// Objects[] slots are reused, so the signature decides; fall back to a search if
		// the object moved to another slot since the check.
		int objnum = -1;
		if (target.index >= 0 && target.index < MAX_OBJECTS && Objects[target.index].type != OBJ_NONE &&
			Objects[target.index].signature == target.signature) {
			objnum = target.index;
		} else {
			objnum = obj_get_by_signature(target.signature);
		}
		if (objnum < 0) {
			statusBar()->showMessage(tr("That object no longer exists."), 5000);
			return;
		}
		// Select it alone, bring it into view, then open whichever editor it uses
		// (the same dispatch a double-click in the viewport goes through).
		fred->unmark_all();
		fred->selectObject(objnum);
		on_actionZoomSelected_triggered(false);
		handleObjectEditor(objnum);
		break;
	}

	case ErrorTarget::Kind::Wing: {
		int wing = -1;
		if (target.index >= 0 && target.index < MAX_WINGS && Wings[target.index].wave_count > 0 &&
			target.name == Wings[target.index].name) {
			wing = target.index;
		} else {
			wing = wing_name_lookup(target.name.c_str());
		}
		if (wing < 0 || Wings[wing].wave_count <= 0) {
			statusBar()->showMessage(tr("That wing no longer exists."), 5000);
			return;
		}
		fred->mark_wing(wing); // selects the whole wing, leader as the current object
		if (query_valid_object(fred->currentObject))
			_viewport->view_object(fred->currentObject);
		on_actionWings_triggered(false);
		break;
	}

	case ErrorTarget::Kind::None:
		break;
	}
}
void FredView::on_actionMission_Cutscenes_triggered(bool)
{
	showSingleInstanceDialog<dialogs::MissionCutscenesDialog>(this, _viewport);
}
void FredView::on_actionSelectionLock_triggered(bool enabled) {
	_viewport->Selection_lock = enabled;
}
void FredView::onUpdateSelectionLock() {
	ui->actionSelectionLock->setChecked(_viewport->Selection_lock);
}
void FredView::onUpdateShipClassBox() {
	_shipClassBox->selectClass(_viewport->cur_model_index);
}
void FredView::onUpdatePropClassBox() {
	if (_viewport->cur_prop_index < 0 && _propClassBox->count() > 0) {
		onPropClassSelected(_propClassBox->itemData(0).value<int>());
	}
	_propClassBox->selectClass(_viewport->cur_prop_index);
}
void FredView::onUpdateOtherClassBox() {
	_otherClassBox->selectClass(static_cast<int>(_viewport->cur_other_kind));
}
void FredView::onShipClassSelected(int ship_class) {
	_viewport->cur_model_index = ship_class;
}
void FredView::onPropClassSelected(int prop_class) {
	_viewport->cur_prop_index = prop_class;
}
void FredView::onOtherKindSelected(int other_kind) {
	_viewport->cur_other_kind = static_cast<OtherKind>(other_kind);
}
void FredView::on_actionAsteroid_Field_triggered(bool) {
	editAsteroidField();
}

void FredView::editAsteroidField() {
	// Single-instance for the same reason as the volumetric editor: two live
	// copies would interleave apply/undo commands.
	if (auto* asteroidFieldEditor = showSingleInstanceDialog<dialogs::AsteroidEditorDialog>(this, _viewport)) {
		connect(asteroidFieldEditor, &QDialog::finished, this, [this]() { fred->updateAllViewports(); });
	}
}
void FredView::on_actionVolumetric_Nebula_triggered(bool)
{
	editVolumetricNebula();
}

void FredView::editVolumetricNebula()
{
	// Kept on showSingleInstanceDialog rather than a bare new/show: two live
	// copies of one editor interleave apply/undo commands, so single-instance
	// is an undo requirement, not just tidiness.
	showSingleInstanceDialog<dialogs::VolumetricNebulaDialog>(this, _viewport);
}
void FredView::on_actionBriefing_triggered(bool) {
	showSingleInstanceDialog<dialogs::BriefingEditorDialog>(this, _viewport);
}
void FredView::on_actionMission_Specs_triggered(bool) {
	showSingleInstanceDialog<dialogs::MissionSpecDialog>(this, _viewport);
}
void FredView::on_actionWaypoint_Paths_triggered(bool) {
	showSingleInstanceDialog<dialogs::WaypointEditorDialog>(this, _viewport);
}
void FredView::on_actionCoordinate_Points_triggered(bool) {
	auto editorDialog = new dialogs::CoordinatePointEditorDialog(this, _viewport);
	editorDialog->setAttribute(Qt::WA_DeleteOnClose);
	editorDialog->show();
}

void FredView::on_actionReorder_Objects_triggered(bool) {
	showSingleInstanceDialog<dialogs::ReorderDialog>(this, _viewport);
}
void FredView::on_actionJump_Nodes_triggered(bool)
{
	showSingleInstanceDialog<dialogs::JumpNodeEditorDialog>(this, _viewport);
}
void FredView::on_actionShips_triggered(bool)
{
	if (!_shipEditorDialog) {
		_shipEditorDialog = new dialogs::ShipEditorDialog(this, _viewport);
		_shipEditorDialog->setAttribute(Qt::WA_DeleteOnClose);
		// When the user closes it, reset our pointer so we can open a new one later
		connect(_shipEditorDialog, &QObject::destroyed, this, [this]() {
			_shipEditorDialog = nullptr;
		});
		_shipEditorDialog->show();
	} else {
		_shipEditorDialog->raise();
		_shipEditorDialog->activateWindow();
	}

}
void FredView::on_actionWings_triggered(bool)
{
	if (!_wingEditorDialog) {
		_wingEditorDialog = new dialogs::WingEditorDialog(this, _viewport);
		_wingEditorDialog->setAttribute(Qt::WA_DeleteOnClose);
		// When the user closes it, reset our pointer so we can open a new one later
		connect(_wingEditorDialog, &QObject::destroyed, this, [this]() { _wingEditorDialog = nullptr; });
		_wingEditorDialog->show();
	} else {
		_wingEditorDialog->raise();
		_wingEditorDialog->activateWindow();
	}
}
void FredView::on_actionProps_triggered(bool)
{
	if (!_propEditorDialog) {
		_propEditorDialog = new dialogs::PropEditorDialog(this, _viewport);
		_propEditorDialog->setAttribute(Qt::WA_DeleteOnClose);
		connect(_propEditorDialog, &QObject::destroyed, this, [this]() { _propEditorDialog = nullptr; });
		_propEditorDialog->show();
	} else {
		_propEditorDialog->raise();
		_propEditorDialog->activateWindow();
	}
}
void FredView::on_actionCampaign_triggered(bool) {
	showSingleInstanceDialog<dialogs::CampaignEditorDialog>(this, _viewport);
}
void FredView::on_actionObject_Orientation_triggered(bool) {
	orientEditorTriggered();
}
void FredView::on_actionCommand_Briefing_triggered(bool) {
	showSingleInstanceDialog<dialogs::CommandBriefingDialog>(this, _viewport);
}
void FredView::on_actionDebriefing_triggered(bool)
{
	showSingleInstanceDialog<dialogs::DebriefingDialog>(this, _viewport);
}
void FredView::on_actionReinforcements_triggered(bool) {
	showSingleInstanceDialog<dialogs::ReinforcementsDialog>(this, _viewport);
}
void FredView::on_actionLoadout_triggered(bool) {
	showSingleInstanceDialog<dialogs::TeamLoadoutDialog>(this, _viewport);
}
void FredView::on_actionVariables_triggered(bool) {
	// VariableDialog takes an extra FredView* for undo-group access.
	showSingleInstanceDialog<dialogs::VariableDialog>(this, _viewport, this);
}

DialogButton FredView::showButtonDialog(DialogType type,
										const SCP_string& title,
										const SCP_string& message,
										const flagset<DialogButton>& buttons) {
	QMessageBox dialog(this);

	dialog.setWindowTitle(QString::fromStdString(title));
	dialog.setText(QString::fromStdString(message));

	QMessageBox::StandardButtons qtButtons{};
	QMessageBox::StandardButton defaultButton = QMessageBox::NoButton;
	if (buttons[DialogButton::Yes]) {
		qtButtons |= QMessageBox::Yes;
		defaultButton = QMessageBox::Yes;
	}
	if (buttons[DialogButton::No]) {
		qtButtons |= QMessageBox::No;
		defaultButton = QMessageBox::No;
	}
	if (buttons[DialogButton::Cancel]) {
		qtButtons |= QMessageBox::Cancel;
		defaultButton = QMessageBox::Cancel;
	}
	if (buttons[DialogButton::Ok]) {
		qtButtons |= QMessageBox::Ok;
		defaultButton = QMessageBox::Ok;
	}
	dialog.setStandardButtons(qtButtons);
	dialog.setDefaultButton(defaultButton);

	QMessageBox::Icon dialogIcon = QMessageBox::Critical;
	switch (type) {
	case DialogType::Error:
		dialogIcon = QMessageBox::Critical;
		break;
	case DialogType::Warning:
		dialogIcon = QMessageBox::Warning;
		break;
	case DialogType::Information:
		dialogIcon = QMessageBox::Information;
		break;
	case DialogType::Question:
		dialogIcon = QMessageBox::Question;
		break;
	}
	dialog.setIcon(dialogIcon);

	auto ret = dialog.exec();

	switch (ret) {
	case QMessageBox::Yes:
		return DialogButton::Yes;
	case QMessageBox::No:
		return DialogButton::No;
	case QMessageBox::Cancel:
		return DialogButton::Cancel;
	case QMessageBox::Ok:
		return DialogButton::Ok;
	default:
		return DialogButton::Cancel;
	}
}
void FredView::editObjectTriggered() {
	handleObjectEditor(fred->currentObject);
}
void FredView::handleObjectEditor(int objNum) {
	if (fred->getNumMarked() > 1) {
		on_actionShips_triggered(false);
	} else {
		Assertion(objNum >= 0, "Popup object is not valid when editObjectTriggered was called!");

			if ((Objects[objNum].type == OBJ_START) || (Objects[objNum].type == OBJ_SHIP)) {
				on_actionShips_triggered(false);
			} else if (Objects[objNum].type == OBJ_PROP) {

				// Select the object before displaying the dialog
				fred->selectObject(objNum);

				on_actionProps_triggered(false);
			} else if (Objects[objNum].type == OBJ_JUMP_NODE || Objects[objNum].type == OBJ_WAYPOINT) {

			// Select the object before displaying the dialog
			fred->selectObject(objNum);

			// Use the existing slot for this to avoid duplicating code
			if (Objects[objNum].type == OBJ_JUMP_NODE) {
				on_actionJump_Nodes_triggered(false);
			} else if (Objects[objNum].type == OBJ_WAYPOINT) {
				// If this is a waypoint, we need to show the waypoint editor
				on_actionWaypoint_Paths_triggered(false);
			}
		} else if (Objects[objNum].type == OBJ_COORDINATE_POINT) {
			fred->selectObject(objNum);
			on_actionCoordinate_Points_triggered(false);
		} else if (Objects[objNum].type == OBJ_POINT) {
			return;
		} else {
			Assertion(false, "Unhandled object type %d!", Objects[objNum].type);
		}
	}
}
void FredView::mouseDoubleClickEvent(QMouseEvent* event) {
	auto viewLocal = ui->centralWidget->mapFromGlobal(event->globalPosition()); 
	auto obj =
		_viewport->select_object(viewLocal.x() * this->devicePixelRatio(), viewLocal.y() * this->devicePixelRatio());

	if (obj >= 0) {
		handleObjectEditor(obj);
	} else {
		// Ignore event
		QWidget::mouseDoubleClickEvent(event);
	}
}
void FredView::orientEditorTriggered() {
	if (Editor::isTransformHeld(fred->currentObject)) {
		fred->reportTransformHeld(fred->currentObject);
		return;
	}
	auto dialog = new dialogs::ObjectOrientEditorDialog(this, _viewport);
	dialog->setAttribute(Qt::WA_DeleteOnClose);
	// This is a modal dialog
	dialog->exec();
}
void FredView::onUpdateEditorActions() {
	ui->actionObject_Orientation->setEnabled(query_valid_object(fred->currentObject));

	const bool validObject = query_valid_object(fred->currentObject);
	const bool hasMarked = fred->getNumMarked() > 0;
	const bool isShip = validObject && Objects[fred->currentObject].type == OBJ_SHIP;
	const bool subsysActive = fred->Render_subsys.do_render;

	ui->actionClone_Marked_Objects->setEnabled(hasMarked);
	ui->actionDelete->setEnabled(hasMarked);
	ui->actionLock_Marked_Objects->setEnabled(hasMarked);
	ui->actionDelete_Wing->setEnabled(fred->cur_wing >= 0);

	// Objects editor — requires a selected object
	ui->actionObject_Orientation->setEnabled(validObject);

	// Level/Align — require something to be selected
	ui->actionLevel_Object->setEnabled(validObject);
	ui->actionAlign_Object->setEnabled(validObject);

	// Mark Wing — only valid when the current object belongs to a wing
	ui->actionMark_Wing->setEnabled(fred->cur_wing != -1);

	// Subsystem navigation — Next requires a ship selected, Prev/Cancel require an active subsystem
	ui->actionNext_Subsystem->setEnabled(isShip);
	ui->actionPrev_Subsystem->setEnabled(subsysActive);
	ui->actionCancel_Subsystem->setEnabled(subsysActive);

}
void FredView::on_actionWingForm_triggered(bool  /*enabled*/) {
	object* ptr = GET_FIRST(&obj_used_list);
	bool found = false;
	while (ptr != END_OF_LIST(&obj_used_list)) {
		if (((ptr->type == OBJ_SHIP) || (ptr->type == OBJ_START)) && (ptr->flags[Object::Object_Flags::Marked])) {
			if (Ships[ptr->instance].flags[Ship::Ship_Flags::Reinforcement]) {
				found = true;
				break;
			}
		}

		ptr = GET_NEXT(ptr);
	}

	if (found) {
		auto button = showButtonDialog(DialogType::Warning,
									   "Reinforcement conflict",
									   "Some of the ships you selected to create a wing are marked as reinforcements. "
										   "Press Ok to clear the flag on all selected ships. Press Cancel to not create the wing.",
									   { DialogButton::Ok, DialogButton::Cancel });
		if (button == DialogButton::Ok) {
			ptr = GET_FIRST(&obj_used_list);
			while (ptr != END_OF_LIST(&obj_used_list)) {
				if (((ptr->type == OBJ_SHIP) || (ptr->type == OBJ_START))
					&& (ptr->flags[Object::Object_Flags::Marked])) {
					fred->set_reinforcement(Ships[ptr->instance].ship_name, 0);
				}

				ptr = GET_NEXT(ptr);
			}
		} else {
			return;
		}
	}

	// Capture pre-formation ship names BEFORE create_wing() renames them.
	SCP_map<int, SCP_string> preFormationNames;
	for (object* pIter = GET_FIRST(&obj_used_list);
	     pIter != END_OF_LIST(&obj_used_list);
	     pIter = GET_NEXT(pIter))
	{
		if ((pIter->type == OBJ_SHIP || pIter->type == OBJ_START)
		    && pIter->flags[Object::Object_Flags::Marked]) {
			preFormationNames[pIter->instance] = Ships[pIter->instance].ship_name;
		}
	}

	if (fred->create_wing() == 0 && fred->cur_wing >= 0) {
		const int wingNum = fred->cur_wing;
		SCP_vector<WingMemberPreState> members;
		for (int i = 0; i < Wings[wingNum].wave_count; i++) {
			WingMemberPreState m;
			m.shipIndex = Wings[wingNum].ship_index[i];
			strcpy_s(m.preName, preFormationNames.count(m.shipIndex)
			         ? preFormationNames[m.shipIndex].c_str()
			         : Ships[m.shipIndex].ship_name);
			members.push_back(m);
		}
		_mainStack->push(new FormWingCommand(wingNum, std::move(members), fred, _viewport));
	}
}
void FredView::on_actionWingDisband_triggered(bool  /*enabled*/) {
	if (fred->query_single_wing_marked()) {
		const int wingNum = fred->cur_wing;
		auto* cmd = new DisbandWingCommand(wingNum, fred, _viewport);
		if (fred->disband_wing(wingNum) == 0) {
			_mainStack->push(cmd);
		} else {
			delete cmd;
		}
	} else {
		showButtonDialog(DialogType::Error,
						 "Error",
						 "One and only one wing must be selected for this operation",
						 { DialogButton::Ok });
	}
}
void FredView::onUpdateWingActionStatus() {
	int count = 0;
	object* ptr;

	if (query_valid_object(fred->currentObject)) {
		ptr = GET_FIRST(&obj_used_list);
		while (ptr != END_OF_LIST(&obj_used_list)) {
			if (ptr->flags[Object::Object_Flags::Marked]) {
				if (ptr->type == OBJ_SHIP) {
					int ship_type = ship_query_general_type(ptr->instance);
					if (ship_type > -1 && (Ship_types[ship_type].flags[Ship::Type_Info_Flags::AI_can_form_wing])) {
						count++;
					}
				}

				if (ptr->type == OBJ_START) {
					count++;
				}
			}

			ptr = GET_NEXT(ptr);
		}
	}

	ui->actionWingForm->setEnabled(count > 0);
	ui->actionWingDisband->setEnabled(fred->query_single_wing_marked());
}
void FredView::on_actionZoomSelected_triggered(bool) {
	if (query_valid_object(fred->currentObject)) {
		if (fred->getNumMarked() > 1) {
			_viewport->view_universe(true);
		} else {
			_viewport->view_object(fred->currentObject);
		}
	}
}
void FredView::on_actionZoomExtents_triggered(bool) {
	_viewport->view_universe(false);
}
std::unique_ptr<IDialog<dialogs::FormWingDialogModel>> FredView::createFormWingDialog() {
	std::unique_ptr<IDialog<dialogs::FormWingDialogModel>> dialog(new dialogs::FormWingDialog(nullptr, _viewport));
	return dialog;
}
bool FredView::showModalDialog(IBaseDialog* dlg) {
	auto qdlg = dynamic_cast<QDialog*>(dlg);
	if (qdlg == nullptr) {
		return false;
	}

	// We need to temporarily reparent the dialog so it's shown in the right location
	auto prevParent = qdlg->parentWidget();
	qdlg->setParent(this, Qt::Dialog);

	auto ret = qdlg->exec();

	qdlg->setParent(prevParent, Qt::Dialog);

	return ret == QDialog::Accepted;
}
void FredView::on_actionSceneBrowser_triggered(bool checked) {
	if (_browserPanel != nullptr) {
		_browserPanel->setVisible(checked);
	}
}
void FredView::on_actionOrbitSelected_triggered(bool enabled) {
	_viewport->camera.setLookatMode(enabled);
	if (_viewport->camera.getLookatMode() && query_valid_object(fred->currentObject)) {
		vec3d v, loc;
		matrix m;

		loc = _viewport->selectionMidpoint(fred->currentObject);
		vm_vec_sub(&v, &loc, &_viewport->camera.view_pos);

		if (v.xyz.x || v.xyz.y || v.xyz.z) {
			vm_vector_2_matrix(&m, &v, NULL, NULL);
			_viewport->camera.view_orient = m;
		}
	}
}
void FredView::on_actionSave_Camera_Pos_triggered(bool) {
	_viewport->camera.savePosition();
}
void FredView::on_actionRestore_Camera_Pos_triggered(bool) {
	_viewport->camera.restorePosition();
	_viewport->needsUpdate();
}
void FredView::on_actionClone_Marked_Objects_triggered(bool) {
	if (fred->getNumMarked() > 0) {
		auto* cmd = new fso::fred::CloneMarkedObjectsCommand(fred, _viewport);
		_mainStack->push(cmd); // redo() calls duplicate_marked_objects()
	}
}
void FredView::on_actionDelete_triggered(bool) {
	if (fred->getNumMarked() <= 0) return;
	auto* cmd = new fso::fred::DeleteObjectsCommand(fred, _viewport);
	fred->delete_marked();
	// Only push undo if all marked objects were actually removed (no reference-check abort).
	if (!cmd->isEmpty() && fred->getNumMarked() == 0) {
		_mainStack->push(cmd); // first redo() is a no-op
	} else {
		delete cmd;
	}
}
void FredView::on_actionDelete_Wing_triggered(bool) {
	if (fred->cur_wing >= 0) {
		const int wingNum = fred->cur_wing;
		auto* cmd = new DeleteWingCommand(wingNum, fred, _viewport);
		if (fred->delete_wing(wingNum, 0) == 0) {
			_mainStack->push(cmd);
		} else {
			delete cmd;
		}
	}
}
void FredView::initializeGroupActions() {
	// This is a bit ugly but it's easier than iterating though all actions in the menu...
	connect(ui->actionGroup_1, &QAction::triggered, this, [this]() { onGroupSelected(1); });
	connect(ui->actionGroup_2, &QAction::triggered, this, [this]() { onGroupSelected(2); });
	connect(ui->actionGroup_3, &QAction::triggered, this, [this]() { onGroupSelected(3); });
	connect(ui->actionGroup_4, &QAction::triggered, this, [this]() { onGroupSelected(4); });
	connect(ui->actionGroup_5, &QAction::triggered, this, [this]() { onGroupSelected(5); });
	connect(ui->actionGroup_6, &QAction::triggered, this, [this]() { onGroupSelected(6); });
	connect(ui->actionGroup_7, &QAction::triggered, this, [this]() { onGroupSelected(7); });
	connect(ui->actionGroup_8, &QAction::triggered, this, [this]() { onGroupSelected(8); });
	connect(ui->actionGroup_9, &QAction::triggered, this, [this]() { onGroupSelected(9); });

	populateSelectByMenus();
}
void FredView::selectMatching(const std::function<bool(const object&)>& matches) {
	fred->unmark_all();
	for (auto objp = GET_FIRST(&obj_used_list); objp != END_OF_LIST(&obj_used_list); objp = GET_NEXT(objp)) {
		if (_viewport->isObjectSelectable(objp) && matches(*objp))
			fred->markObject(OBJ_INDEX(objp));
	}
}
int FredView::countSelectable(const std::function<bool(const object&)>& matches) const {
	int count = 0;
	for (auto objp = GET_FIRST(&obj_used_list); objp != END_OF_LIST(&obj_used_list); objp = GET_NEXT(objp)) {
		if (_viewport->isObjectSelectable(objp) && matches(*objp))
			++count;
	}
	return count;
}
void FredView::populateSelectByMenus() {
	// One item per set: "Name (count)", disabled when there's nothing in it to select
	auto addItem = [this](QMenu* menu, const QString& name, const std::function<bool(const object&)>& matches) {
		const int count = countSelectable(matches);
		auto* action = menu->addAction(tr("%1 (%2)").arg(name).arg(count));
		action->setEnabled(count > 0);
		connect(action, &QAction::triggered, this, [this, matches]() { selectMatching(matches); });
	};
	auto isShip = [](const object& o) { return o.type == OBJ_SHIP || o.type == OBJ_START; };

	connect(ui->menuSelect_Layer, &QMenu::aboutToShow, this, [this, addItem]() {
		ui->menuSelect_Layer->clear();
		for (const auto& layerName : _viewport->getLayerNames()) {
			addItem(ui->menuSelect_Layer, QString::fromStdString(layerName), [this, layerName](const object& o) {
				return _viewport->getObjectLayerName(OBJ_INDEX(&o)) == layerName;
			});
		}
	});

	// every IFF the tables define, so a mod's IFFs show up
	connect(ui->menuSelect_IFF, &QMenu::aboutToShow, this, [this, addItem, isShip]() {
		ui->menuSelect_IFF->clear();
		for (int team = 0; team < static_cast<int>(Iff_info.size()); ++team) {
			addItem(ui->menuSelect_IFF, QString::fromUtf8(Iff_info[team].iff_name), [team, isShip](const object& o) {
				return isShip(o) && Ships[o.instance].team == team;
			});
		}
	});

	// only the ship types the mission has, in ships.tbl order; there are many more in the table
	connect(ui->menuSelect_Ship_Type, &QMenu::aboutToShow, this, [this, addItem, isShip]() {
		ui->menuSelect_Ship_Type->clear();
		auto typeOf = [](const object& o) {
			const int cls = Ships[o.instance].ship_info_index;
			return (cls >= 0 && cls < ship_info_size()) ? Ship_info[cls].class_type : -1;
		};
		SCP_vector<bool> present(Ship_types.size(), false);
		for (auto objp = GET_FIRST(&obj_used_list); objp != END_OF_LIST(&obj_used_list); objp = GET_NEXT(objp)) {
			if (!isShip(*objp))
				continue;
			const int type = typeOf(*objp);
			if (SCP_vector_inbounds(present, type))
				present[type] = true;
		}
		for (int type = 0; type < static_cast<int>(Ship_types.size()); ++type) {
			if (!present[type])
				continue;
			QString name = QString::fromUtf8(Ship_types[type].name);
			if (!name.isEmpty())
				name[0] = name[0].toUpper();
			addItem(ui->menuSelect_Ship_Type, name, [type, isShip, typeOf](const object& o) {
				return isShip(o) && typeOf(o) == type;
			});
		}
		if (ui->menuSelect_Ship_Type->isEmpty())
			ui->menuSelect_Ship_Type->addAction(tr("No ships"))->setEnabled(false);
	});

	connect(ui->menuSelect_Object_Type, &QMenu::aboutToShow, this, [this, addItem]() {
		ui->menuSelect_Object_Type->clear();
		// separate like the Layer Manager's Ships and Player Starts filters
		const std::pair<int, QString> types[] = {
			{OBJ_SHIP, tr("Ships")},
			{OBJ_START, tr("Player Starts")},
			{OBJ_PROP, tr("Props")},
			{OBJ_WAYPOINT, tr("Waypoints")},
			{OBJ_JUMP_NODE, tr("Jump Nodes")},
			{OBJ_COORDINATE_POINT, tr("Coordinate Points")},
		};
		for (const auto& [type, name] : types) {
			addItem(ui->menuSelect_Object_Type, name, [type = type](const object& o) { return o.type == type; });
		}
	});
}
// Selection groups are a bitmask with group N as bit N-1, as in FRED2, so an object can be in
// several groups (see Editor::getSelectionGroups). A waypoint path is grouped as a whole.
void FredView::onGroupSelected(int group) {
	const int bit = 1 << (group - 1);
	fred->unmark_all();
	for (auto objp = GET_FIRST(&obj_used_list); objp != END_OF_LIST(&obj_used_list); objp = GET_NEXT(objp)) {
		const int objnum = OBJ_INDEX(objp);
		// as Select All: hidden objects and hidden layers are left out
		if ((Editor::getSelectionGroups(objnum) & bit) != 0 && _viewport->isObjectSelectable(objp)) {
			fred->markObject(objnum);
		}
	}
}
void FredView::editSelectionGroups(const SCP_vector<int>& objnums, QWidget* parent) {
	const auto states = fso::fred::selectionGroupStates(objnums);
	QVector<std::pair<QString, int>> options;
	bool mixed = false;
	for (int g = 0; g < fso::fred::NUM_SELECTION_GROUPS; ++g) {
		options.append({tr("Group %1").arg(g + 1), states[g]});
		mixed = mixed || states[g] == Qt::PartiallyChecked;
	}

	fso::fred::dialogs::CheckBoxListDialog dlg(parent);
	dlg.setCaption(tr("Groups"));
	// before setOptions: the items are built tristate or not
	dlg.setTristate(mixed);
	dlg.setOptions(options);
	if (dlg.exec() != QDialog::Accepted)
		return;

	int add = 0, remove = 0;
	for (const auto& [name, state] : dlg.getFlags()) {
		for (int g = 0; g < fso::fred::NUM_SELECTION_GROUPS; ++g) {
			if (name != options[g].first)
				continue;
			if (state == Qt::Checked)
				add |= 1 << g;
			else if (state == Qt::Unchecked)
				remove |= 1 << g;
		}
	}
	fso::fred::pushSelectionGroups(objnums, add, remove, fred, _mainStack);
}
void FredView::on_actionControl_Object_triggered(bool) {
	_viewport->camera.toggleControlMode();
}
void FredView::on_actionLevel_Object_triggered(bool) {
	// Snapshot before state for all marked objects.
	SCP_vector<fso::fred::ObjectOrientChange> changes;
	for (const object* p = GET_FIRST(&obj_used_list);
	     p != END_OF_LIST(&obj_used_list); p = GET_NEXT(p))
	{
		if (p->flags[Object::Object_Flags::Marked]) {
			changes.push_back({p->signature, p->orient, {}});
		}
	}
	_viewport->level_controlled();
	// Capture after state and filter unchanged entries.
	for (auto& c : changes) {
		const int cur = obj_get_by_signature(c.signature);
		if (cur >= 0) c.orientAfter = Objects[cur].orient;
	}
	changes.erase(std::remove_if(changes.begin(), changes.end(),
	    [](const fso::fred::ObjectOrientChange& c) {
	        return vm_matrix_cmp(&c.orientBefore, &c.orientAfter) == 0;
	    }), changes.end());
	if (!changes.empty()) {
		_mainStack->push(new fso::fred::LevelObjectsCommand(std::move(changes), fred, _viewport));
	}
}
void FredView::on_actionAlign_Object_triggered(bool) {
	SCP_vector<fso::fred::ObjectOrientChange> changes;
	for (const object* p = GET_FIRST(&obj_used_list);
	     p != END_OF_LIST(&obj_used_list); p = GET_NEXT(p))
	{
		if (p->flags[Object::Object_Flags::Marked]) {
			changes.push_back({p->signature, p->orient, {}});
		}
	}
	_viewport->verticalize_controlled();
	for (auto& c : changes) {
		const int cur = obj_get_by_signature(c.signature);
		if (cur >= 0) c.orientAfter = Objects[cur].orient;
	}
	changes.erase(std::remove_if(changes.begin(), changes.end(),
	    [](const fso::fred::ObjectOrientChange& c) {
	        return vm_matrix_cmp(&c.orientBefore, &c.orientAfter) == 0;
	    }), changes.end());
	if (!changes.empty()) {
		_mainStack->push(new fso::fred::AlignObjectsCommand(std::move(changes), fred, _viewport));
	}
}
void FredView::on_actionNext_Subsystem_triggered(bool) {
	fred->select_next_subsystem();
}
void FredView::on_actionPrev_Subsystem_triggered(bool) {
	fred->select_previous_subsystem();
}
void FredView::on_actionCancel_Subsystem_triggered(bool) {
	fred->cancel_select_subsystem();
}
void FredView::on_actionNext_Object_triggered(bool) {
	fred->select_next_object();
}
void FredView::on_actionPrev_Object_triggered(bool) {
	fred->select_previous_object();
}
void FredView::on_actionMark_Wing_triggered(bool) {
	if (fred->cur_wing != -1) {
		fred->mark_wing(fred->cur_wing);
	}
}
void FredView::on_actionError_Checker_triggered(bool) {
	openAndRunErrorChecker();
}

void FredView::openAndRunErrorChecker() {
	if (!_errorCheckerDialog) {
		_errorCheckerDialog = new dialogs::ErrorCheckerDialog(this, _viewport);
		_errorCheckerDialog->setAttribute(Qt::WA_DeleteOnClose);
		connect(_errorCheckerDialog, &dialogs::ErrorCheckerDialog::navigationRequested,
			this, &FredView::showErrorTarget);
		connect(_errorCheckerDialog, &QObject::destroyed, this, [this]() {
			_errorCheckerDialog = nullptr;
		});
	}
	_errorCheckerDialog->show();
	_errorCheckerDialog->raise();
	_errorCheckerDialog->activateWindow();
	_errorCheckerDialog->runCheck();
}

void FredView::autoRunErrorChecker() {
	if (!_errorCheckerDialog) {
		_errorCheckerDialog = new dialogs::ErrorCheckerDialog(this, _viewport);
		_errorCheckerDialog->setAttribute(Qt::WA_DeleteOnClose);
		connect(_errorCheckerDialog, &dialogs::ErrorCheckerDialog::navigationRequested,
			this, &FredView::showErrorTarget);
		connect(_errorCheckerDialog, &QObject::destroyed, this, [this]() {
			_errorCheckerDialog = nullptr;
		});
	}

	// Consume the one-shot "force review" flag (set e.g. after a data migration
	// when the designer asked to review now). When set, we force the dialog open
	// and override the display filter to include potentials for this session.
	const bool forceReview = _viewport->Error_checker_force_display_potentials_once;
	_viewport->Error_checker_force_display_potentials_once = false;
	_errorCheckerDialog->setForcePotentialsDisplay(forceReview);

	// Never silently mutate mission data on an automatic (load-triggered) check.
	// The designer can apply auto-corrections explicitly via the error checker dialog.
	const bool savedCorrections = _viewport->Error_checker_apply_auto_corrections;
	_viewport->Error_checker_apply_auto_corrections = false;
	bool errors = _errorCheckerDialog->runCheck();
	_viewport->Error_checker_apply_auto_corrections = savedCorrections;

	if (forceReview) {
		_errorCheckerDialog->show();
		_errorCheckerDialog->raise();
		_errorCheckerDialog->activateWindow();
		return;
	}

	if (_errorCheckerDialog->isVisible()) {
		if (errors) {
			_errorCheckerDialog->raise();
			_errorCheckerDialog->activateWindow();
		}
		return;
	}

	if (!errors) {
		return;
	}

	QMessageBox msgBox(this);
	msgBox.setIcon(QMessageBox::Warning);
	msgBox.setWindowTitle(tr("Mission Errors Detected"));
	msgBox.setText(tr("Errors were detected in the mission."));
	auto* showBtn = msgBox.addButton(tr("Show Errors"), QMessageBox::AcceptRole);
	msgBox.addButton(tr("Dismiss"), QMessageBox::RejectRole);
	msgBox.exec();

	if (msgBox.clickedButton() == showBtn) {
		_errorCheckerDialog->show();
		_errorCheckerDialog->raise();
		_errorCheckerDialog->activateWindow();
	}
}
void FredView::on_actionHelp_Topics_triggered(bool) {
	// Keep a single instance alive for the session.  The help engine's contentWidget(),
	// indexWidget(), and search widgets are singletons owned by the engine.
	static QPointer<dialogs::HelpTopicsDialog> s_helpDialog;
	if (!s_helpDialog)
		s_helpDialog = new dialogs::HelpTopicsDialog(this);
	s_helpDialog->show();
	s_helpDialog->raise();
	s_helpDialog->activateWindow();
}

void FredView::on_actionAbout_triggered(bool) {
	showSingleInstanceDialog<dialogs::AboutDialog>(this, _viewport);
}
void FredView::on_actionMission_Statistics_triggered(bool) {
	showSingleInstanceDialog<dialogs::MissionStatsDialog>(this, _viewport);
}

void FredView::on_actionBackground_triggered(bool) {
	showSingleInstanceDialog<dialogs::BackgroundEditorDialog>(this, _viewport);
}

void FredView::on_actionShield_System_triggered(bool) {
	showSingleInstanceDialog<dialogs::ShieldSystemDialog>(this, _viewport);
}

void FredView::on_actionSet_Global_Ship_Flags_triggered(bool) {
	showSingleInstanceDialog<dialogs::GlobalShipFlagsDialog>(this, _viewport);
}

void FredView::on_actionVoice_Acting_Manager_triggered(bool) {
	showSingleInstanceDialog<dialogs::VoiceActingManager>(this, _viewport);
}
void FredView::on_actionMission_Goals_triggered(bool) {
	showSingleInstanceDialog<dialogs::MissionGoalsDialog>(this, _viewport);
}

void FredView::on_actionMusic_Player_triggered(bool)
{
	showSingleInstanceDialog<dialogs::MusicPlayerDialog>(this, _viewport);
}

void FredView::on_actionCalculate_Relative_Coordinates_triggered(bool) {
	showSingleInstanceDialog<dialogs::RelativeCoordinatesDialog>(this, _viewport);
}

void FredView::on_actionFiction_Viewer_triggered(bool) {
	showSingleInstanceDialog<dialogs::FictionViewerDialog>(this, _viewport);
}

void FredView::on_actionWaypointPathGenerator_triggered(bool) {
	showSingleInstanceDialog<dialogs::WaypointPathGeneratorDialog>(this, _viewport);
}
} // namespace fred
} // namespace fso
