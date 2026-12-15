#include "preview_dialog.h"

#include "common-src/helpers.h"
#include "common-src/libp2p/p2p_api.h"
#include "common-src/settings/settings_manager.h"
#include "common-src/timeline_slider/timeline_slider.h"
#include "common-src/vapoursynth/vapoursynth_script_processor.h"
#include "display_capabilities.h"
#include "preview_advanced_settings_dialog.h"
#include "preview_dialog.h"
#include "scroll_navigator.h"
#include "settings/settings_dialog.h"

#include "preview_advanced_settings_dialog.h"
#include "scroll_navigator.h"
#include "zoom_ratio_spinbox.h"

#include <VSHelper4.h>
#include <VapourSynth4.h>

#include <QAction>
#include <QActionGroup>
#include <QByteArray>
#include <QClipboard>
#include <QCloseEvent>
#include <QCursor>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QImageWriter>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMenu>
#include <QMessageBox>
#include <QMoveEvent>
#include <QPoint>
#include <QResizeEvent>
#include <QScrollBar>
#include <QShowEvent>
#include <QStandardPaths>
#include <QTimer>
#include <QWindow>
#include <algorithm>
#include <chrono>
#include <cmath>

#include <QMediaDevices>
#include <random>

// Random numbers
std::random_device rd;
std::mt19937_64 gen(rd());
std::uniform_int_distribution<int64_t> unif16(-32768, 32768);

static inline uint16_t dither32to16(uint32_t a)
{
  int64_t perturbed = VSMAX(VSMIN((int64_t)a + unif16(gen) + unif16(gen) + 32768, 0xFFFFFFFF), 0);
  uint16_t base = perturbed >> 16;
  return base;
}

static inline int16_t dither32Fto16(float a)
{
  static double den = 65536 * 32767;
  float perturbed = VSMAX(VSMIN(a + 1.0f + (float)((unif16(gen) + unif16(gen)) / den), 2.0f), 0.0f);
  return int(perturbed * 32767.0f) - 32767;
}

PreviewDialog::AudioFrame::AudioFrame() : number(-1), outputIndex(-1), data(QByteArray()) {}

PreviewDialog::AudioFrame::AudioFrame(int a_number, int a_outputIndex, QByteArray a_data)
  : number(a_number), outputIndex(a_outputIndex), data(a_data)
{
  data.detach();
}

bool PreviewDialog::AudioFrame::operator==(const AudioFrame &a_other) const
{
  return ((number == a_other.number) && (outputIndex == a_other.outputIndex));
}

//==============================================================================

#define BEGIN_CROP_VALUES_CHANGE \
if(m_changingCropValues) \
  return; \
  m_changingCropValues = true;

#define END_CROP_VALUES_CHANGE \
m_changingCropValues = false;

//==============================================================================

const char TIMELINE_BOOKMARKS_FILE_SUFFIX[] = ".bookmarks";

//==============================================================================

PreviewDialog::PreviewDialog(SettingsManager *a_pSettingsManager, VSScriptLibrary *a_pVSScriptLibrary, bool a_inPreviewer,
                             QWidget *a_pParent)
  : VSScriptProcessorDialog(a_pSettingsManager, a_pVSScriptLibrary, a_pParent), m_pAdvancedSettingsDialog(nullptr), m_frameExpected(0),
    m_frameTimestampExpected(0), m_frameShown(-1), m_lastFrameRequestedForPlay(-1), m_bigFrameStep(10), m_cpFrame(nullptr),
    m_cpPreviewFrame(nullptr), m_changingCropValues(false), m_pPreviewContextMenu(nullptr), m_pActionFrameToClipboard(nullptr),
    m_pActionSaveSnapshot(nullptr), m_pActionToggleZoomPanel(nullptr), m_pMenuZoomModes(nullptr), m_pActionGroupZoomModes(nullptr),
    m_pActionSetZoomModeNoZoom(nullptr), m_pActionSetZoomModeFixedRatio(nullptr), m_pActionSetZoomModeFitToFrame(nullptr),
    m_pMenuZoomScaleModes(nullptr), m_pActionGroupZoomScaleModes(nullptr), m_pActionSetZoomScaleModeNearest(nullptr),
    m_pActionSetZoomScaleModeBilinear(nullptr), m_pActionToggleCropPanel(nullptr), m_pActionToggleTimeLinePanel(nullptr),
    m_pMenuTimeLineModes(nullptr), m_pActionGroupTimeLineModes(nullptr), m_pActionSetTimeLineModeTime(nullptr),
    m_pActionSetTimeLineModeFrames(nullptr), m_pActionTimeStepForward(nullptr), m_pActionTimeStepBack(nullptr),
    m_pActionPasteCropSnippetIntoScript(nullptr), m_pActionAdvancedSettingsDialog(nullptr), m_pActionToggleColorPicker(nullptr),
    m_pActionPlay(nullptr), m_pActionLoadChapters(nullptr), m_pActionClearBookmarks(nullptr), m_pActionBookmarkCurrentFrame(nullptr),
    m_pActionUnbookmarkCurrentFrame(nullptr), m_pActionGoToPreviousBookmark(nullptr), m_pActionGoToNextBookmark(nullptr),
    m_pActionPasteShownFrameNumberIntoScript(nullptr), m_pActionJumpToFrame(nullptr), m_pActionToggleFramePropsPanel(nullptr),
    m_pActionSwitchToOutputIndex0(nullptr), m_pActionSwitchToOutputIndex1(nullptr), m_pActionSwitchToOutputIndex2(nullptr),
    m_pActionSwitchToOutputIndex3(nullptr), m_pActionSwitchToOutputIndex4(nullptr), m_pActionSwitchToOutputIndex5(nullptr),
    m_pActionSwitchToOutputIndex6(nullptr), m_pActionSwitchToOutputIndex7(nullptr), m_pActionSwitchToOutputIndex8(nullptr),
    m_pActionSwitchToOutputIndex9(nullptr), m_pActionSwitchToOutputIndex10(nullptr), m_pActionSwitchToOutputIndex11(nullptr),
    m_pActionSwitchToOutputIndex12(nullptr), m_pActionSwitchToOutputIndex13(nullptr), m_pActionSwitchToOutputIndex14(nullptr),
    m_pActionSwitchToOutputIndex15(nullptr), m_pActionSwitchToOutputIndex16(nullptr), m_pActionSwitchToOutputIndex17(nullptr),
    m_pActionSwitchToOutputIndex18(nullptr), m_pActionSwitchToOutputIndex19(nullptr), m_pActionSwitchToPreviousOutputIndex(nullptr),
    m_pActionSwitchToNextOutputIndex(nullptr), m_playing(false), m_processingPlayQueue(false), m_nativePlaybackRate(false),
    m_secondsBetweenFrames(0), m_pPlayTimer(nullptr), m_alwaysKeepCurrentFrame(DEFAULT_ALWAYS_KEEP_CURRENT_FRAME),
    m_pGeometrySaveTimer(nullptr), m_devicePixelRatio(-1), m_pFramePropsPanel(nullptr), m_toChangeTitle(false), m_inPreviewer(a_inPreviewer)
{
  vsedit::disableFontKerning(this);
  m_ui.setupUi(this);
  setWindowIcon(QIcon(":preview.png"));

  m_iconPlay = QIcon(":play.png");
  m_iconPause = QIcon(":pause.png");

  m_pAdvancedSettingsDialog = new PreviewAdvancedSettingsDialog(m_pSettingsManager, this);

  m_pPlayTimer = new QTimer(this);
  m_pPlayTimer->setTimerType(Qt::PreciseTimer);
  m_pPlayTimer->setSingleShot(true);

  m_pFramePropsPanel = new FramePropsPanel(a_pSettingsManager, this);

  createActionsAndMenus();

  createStatusBar();
  m_pStatusBarWidget->setColorPickerVisible(m_pSettingsManager->getColorPickerVisible());

  m_ui.frameNumberSlider->setBigStep(m_bigFrameStep);
  m_ui.frameNumberSlider->setDisplayMode(m_pSettingsManager->getTimeLineMode());

  m_ui.frameToClipboardButton->setDefaultAction(m_pActionFrameToClipboard);
  m_ui.saveSnapshotButton->setDefaultAction(m_pActionSaveSnapshot);
  m_ui.advancedSettingsButton->setDefaultAction(m_pActionAdvancedSettingsDialog);

  setUpZoomPanel();
  setUpCropPanel();
  setUpTimeLinePanel();

  m_ui.colorPickerButton->setDefaultAction(m_pActionToggleColorPicker);

  m_pGeometrySaveTimer = new QTimer(this);
  m_pGeometrySaveTimer->setInterval(DEFAULT_WINDOW_GEOMETRY_SAVE_DELAY);
  connect(m_pGeometrySaveTimer, &QTimer::timeout, this, &PreviewDialog::slotSaveGeometry);

  m_windowGeometry = m_pSettingsManager->getPreviewDialogGeometry();
  if (!m_windowGeometry.isEmpty()) restoreGeometry(m_windowGeometry);

  connect(m_pAdvancedSettingsDialog, SIGNAL(signalSettingsChanged()), this, SLOT(slotAdvancedSettingsChanged()));
  connect(m_ui.frameNumberSlider, SIGNAL(signalFrameChanged(int, bool)), this, SLOT(slotShowFrame(int, bool)));
  connect(m_ui.frameNumberSpinBox, SIGNAL(valueChanged(int)), this, SLOT(slotShowFrame(int)));
  connect(m_ui.previewArea, SIGNAL(signalSizeChanged()), this, SLOT(slotPreviewAreaSizeChanged()));
  connect(m_ui.previewArea, &PreviewArea::signalGpuDisplayLost, this, &PreviewDialog::setPreviewPixmap);
  connect(m_ui.previewArea, SIGNAL(signalCtrlWheel(QPoint)), this, SLOT(slotPreviewAreaCtrlWheel(QPoint)));
  connect(m_ui.previewArea, SIGNAL(signalMouseMiddleButtonReleased()), this, SLOT(slotPreviewAreaMouseMiddleButtonReleased()));
  connect(m_ui.previewArea, SIGNAL(signalMouseRightButtonReleased()), this, SLOT(slotPreviewAreaMouseRightButtonReleased()));
  connect(m_ui.previewArea, SIGNAL(signalMouseOverPoint(double, double)), this, SLOT(slotPreviewAreaMouseOverPoint(double, double)));
  connect(m_ui.previewArea, &PreviewArea::signalHighBitDepthStatus, this,
          [this](bool a_isError, const QString &a_message) { emit signalWriteLogMessage(a_isError ? mtWarning : mtInformation, a_message); });
  updateHighBitDepthOutput();
  connect(m_pPlayTimer, SIGNAL(timeout()), this, SLOT(slotProcessPlayQueue()));
  connect(this, SIGNAL(signalProcessorIdle(bool)), this, SLOT(slotEnableSwitchOutputIndex(bool)));
  connect(this, &PreviewDialog::signalProcessorIdle, this, [this](bool a_idle) {
    if (a_idle) applyPendingJump();
  });

#ifdef Q_OS_WIN
  qputenv("QT_MEDIA_BACKEND", QString("windows").toLocal8Bit());
#endif

  m_pAudioPlayTimer = new QTimer(this);
  m_pAudioPlayTimer->setTimerType(Qt::PreciseTimer);
  m_pAudioPlayTimer->setSingleShot(true);

  connect(m_pAudioPlayTimer, &QTimer::timeout, this, &PreviewDialog::slotProcessAudioPlayQueue);

  m_pAudioWithVideoTimer = new QTimer(this);
  m_pAudioWithVideoTimer->setTimerType(Qt::PreciseTimer);
  m_pAudioWithVideoTimer->setInterval(10);
  connect(m_pAudioWithVideoTimer, &QTimer::timeout, this, &PreviewDialog::slotFeedAudioWithVideo);

  slotSettingsChanged();

  if (m_inPreviewer) {
    m_frameExpected = m_pSettingsManager->getLastPreviewFrame(true);
    m_frameTimestampExpected = m_pSettingsManager->getLastPreviewTimestamp(true);
    QPoint scrollBarPos = loadLastScrollBarPositions();
    m_ui.previewArea->getScrollBarPositionsFromPreviewer(scrollBarPos);
  }
  else if (m_pSettingsManager->getRememberLastPreviewFrame()) {
    m_frameExpected = m_pSettingsManager->getLastPreviewFrame();
    m_frameTimestampExpected = m_pSettingsManager->getLastPreviewTimestamp();
    setScriptName(m_pSettingsManager->getLastUsedPath());
  }
}

// END OF PreviewDialog::PreviewDialog(SettingsManager * a_pSettingsManager,
//		VSScriptLibrary * a_pVSScriptLibrary, QWidget * a_pParent)
//==============================================================================

PreviewDialog::~PreviewDialog()
{
  if (m_pGeometrySaveTimer->isActive()) {
    m_pGeometrySaveTimer->stop();
    slotSaveGeometry();
  }
  delete m_pFramePropsPanel;
}

// END OF PreviewDialog::~PreviewDialog()
//==============================================================================

void PreviewDialog::setScriptName(const QString &a_scriptName)
{
  VSScriptProcessorDialog::setScriptName(a_scriptName);
  setTitle();
}

// END OF void PreviewDialog::setScriptName(const QString & a_scriptName)
//==============================================================================

void PreviewDialog::previewScript(const QString &a_script, const QString &a_scriptName)
{
  // a jump asked for the previous script does not carry over to this one
  m_jumpAfterPreview.reset();
  // a script that was still waiting is replaced; what was loaded before it stays the previous script
  const QString previousScript = m_deferredPreview ? m_deferredPreviousScript : script();
  const QString previousScriptName = m_deferredPreview ? m_deferredPreviousScriptName : scriptName();
  m_deferredPreview = false;
  loadPreview(a_script, a_scriptName, previousScript, previousScriptName);
}

PreviewDialog::PreviewLoad PreviewDialog::loadPreview(const QString &a_script, const QString &a_scriptName,
                                                      const QString &previousScript, const QString &previousScriptName)
{
  m_scriptTextChanged = false;

  // a reload keeps the output the user picked; stopAndCleanUp() resets it to 0
  const int outputIndex = m_outputIndex;
  if (!m_inPreviewer) stopAndCleanUp();
  m_outputIndex = outputIndex;

  bool initialized = initialize(a_script, a_scriptName, ProcessReason::Preview);
  // the previous script cannot be freed while frame requests run (a filter call cannot be cancelled): queued
  // requests are dropped, and slotScriptProcessorFinalized() loads this script once the running ones are done
  if (!initialized && m_wantToFinalize) {
    m_deferredPreview = true;
    m_deferredScript = a_script;
    m_deferredScriptName = a_scriptName;
    m_deferredPreviousScript = previousScript;
    m_deferredPreviousScriptName = previousScriptName;
    emit signalWriteLogMessage(mtWarning, tr("Frame requests of the previous script are still running; "
                                             "%1 loads when they are done.").arg(a_scriptName.isEmpty() ? tr("the script") : a_scriptName));
    return PreviewLoad::Deferred;
  }
  // a reloaded script without the selected output falls back to output 0
  if (!initialized && m_outputIndex != 0) {
    m_outputIndex = 0;
    initialized = initialize(a_script, a_scriptName, ProcessReason::Preview);
  }
  if (!initialized) return PreviewLoad::Failed;

  m_outputIndices = m_pVapourSynthScriptProcessor->getOutputIndices();
  if (m_outputIndices.size() > 0) {
    // refilling the list would otherwise switch to its first entry through the previous script's connection
    m_ui.outputIndexComboBox->disconnect(m_outputIndexComboBoxConnection);
    m_ui.outputIndexComboBox->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_ui.outputIndexComboBox->clear();
    for (auto i : m_outputIndices) m_ui.outputIndexComboBox->addItem(QString::number(i));
    m_ui.outputIndexComboBox->setCurrentText(QString::number(m_outputIndex));
  }
  else {
    // Use old layout
    m_ui.outputIndexLabel->hide();
    m_ui.outputIndexComboBox->hide();
    m_ui.frameLabel->hide();
  }

  int lastFrameNumber;

  auto mt = m_nodeInfo[m_outputIndex].mediaType();
  if (mt == mtVideo) {
    // a reload that fell back from an audio output gives the picture controls back
    if (m_currentIsAudio) {
      stopAudioOutput();
      m_ui.cropCheckButton->setEnabled(true);
      m_pActionToggleCropPanel->setEnabled(true);
      m_ui.saveSnapshotButton->setEnabled(true);
      m_pActionSaveSnapshot->setEnabled(true);
      m_ui.playFpsLimitSpinBox->setEnabled(true);
      m_ui.playFpsLimitModeComboBox->setEnabled(true);
    }
    m_currentIsAudio = false;
    const VSVideoInfo *vi = m_nodeInfo[m_outputIndex].getAsVideo();
    if (!vi) return PreviewLoad::Failed;

    lastFrameNumber = vi->numFrames - 1;
    m_ui.frameNumberSpinBox->setMaximum(lastFrameNumber);
    m_ui.frameNumberSlider->setFramesNumber(vi->numFrames, false);
    auto fpsPair = m_nodeInfo[m_outputIndex].fpsPair();
    m_fpsNum = fpsPair.first;
    m_fpsDen = fpsPair.second;
    m_ui.frameNumberSlider->setFPS(m_fpsDen == 0 ? 0.0 : (double)m_fpsNum / (double)m_fpsDen);
  }
  else {
    m_currentIsAudio = true;
    const VSAudioInfo *ai = m_nodeInfo[m_outputIndex].getAsAudio();
    if (!ai) return PreviewLoad::Failed;

    lastFrameNumber = ai->numFrames - 1;
    m_ui.frameNumberSpinBox->setMaximum(lastFrameNumber);
    m_ui.frameNumberSlider->setFramesNumber(ai->numFrames, false);
    auto fpsPair = m_nodeInfo[m_outputIndex].fpsPair();
    m_fpsNum = fpsPair.first;
    m_fpsDen = fpsPair.second;
    m_ui.frameNumberSlider->setFPS((double)m_fpsNum / (double)m_fpsDen);

    if (m_ui.cropCheckButton->isChecked()) m_ui.cropCheckButton->click();
    m_ui.cropCheckButton->setEnabled(false);
    m_pActionToggleCropPanel->setEnabled(false);
    m_ui.saveSnapshotButton->setEnabled(false);
    m_pActionSaveSnapshot->setEnabled(false);
    m_pStatusBarWidget->setColorPickerString("");
    m_ui.playFpsLimitSpinBox->setEnabled(false);
    m_ui.playFpsLimitModeComboBox->setEnabled(false);
    int comboIndex = m_ui.playFpsLimitModeComboBox->findData((int)PlayFPSLimitMode::FromVideo);
    if (comboIndex != -1) m_ui.playFpsLimitModeComboBox->setCurrentIndex(comboIndex);

    setAudioOutput();
  }

  bool scriptChanged = ((previousScript != a_script) && (previousScriptName != a_scriptName));

  if (scriptChanged && (!m_alwaysKeepCurrentFrame)) {
    m_frameExpected = 0;
    m_ui.previewArea->setPixmap(QPixmap());
  }

  if (m_frameExpected > lastFrameNumber) m_frameExpected = lastFrameNumber;

  resetCropSpinBoxes();

  slotSetPlayFPSLimit();

  setScriptName(a_scriptName);

  loadTimelineBookmarks();

  if (m_pSettingsManager->getPreviewDialogMaximized())
    showMaximized();
  else
    showNormal();

  auto timelineMode = m_pSettingsManager->getTimeLineMode();
  if (timelineMode == TimeLineSlider::DisplayMode::Frames)
    m_frameTimestampExpected = frameToTimestamp(m_frameExpected);
  else
    m_frameExpected = timestampToFrame(m_frameTimestampExpected);

  if (m_frameExpected > lastFrameNumber)
    setExpectedFrame(lastFrameNumber);
  else if (m_frameExpected < 0)
    setExpectedFrame(0);

  slotShowFrame(m_frameExpected, false);

  if (m_outputIndices.size() > 0) {
    m_ui.outputIndexComboBox->disconnect(m_outputIndexComboBoxConnection);

    m_outputIndexComboBoxConnection = connect(m_ui.outputIndexComboBox,
                                              &QComboBox::currentTextChanged,
                                              [this]()
                                              {
                                                int idx = m_ui.outputIndexComboBox->currentText().toInt();
                                                slotSwitchOutputIndex(idx);
                                              });
  }
  findAudioWithVideo();

  setTitle();
  return PreviewLoad::Loaded;
}

// END OF PreviewDialog::PreviewLoad PreviewDialog::loadPreview(const QString& a_script,
//		const QString& a_scriptName, ...)
//==============================================================================

void PreviewDialog::slotScriptProcessorFinalized()
{
  const bool closing = m_wantToClose;
  VSScriptProcessorDialog::slotScriptProcessorFinalized();
  if (!m_deferredPreview) return;
  if (closing) {
    m_deferredPreview = false;
    m_jumpAfterPreview.reset();
    return;
  }
  // queued: the processor finalizes from inside its own frame queue handling
  QMetaObject::invokeMethod(this, &PreviewDialog::runDeferredPreview, Qt::QueuedConnection);
}

void PreviewDialog::runDeferredPreview()
{
  if (!m_deferredPreview) return;
  m_deferredPreview = false;
  const PreviewLoad result = loadPreview(m_deferredScript, m_deferredScriptName, m_deferredPreviousScript,
                                         m_deferredPreviousScriptName);
  if (result == PreviewLoad::Deferred) return;

  const std::optional<int> jump = m_jumpAfterPreview;
  m_jumpAfterPreview.reset();
  if (result == PreviewLoad::Loaded && jump) {
    const QString note = ipcJumpToFrame(*jump);
    if (!note.isEmpty()) emit signalWriteLogMessage(mtWarning, note);
  }
  emit signalDeferredPreviewDone(result == PreviewLoad::Loaded);
}

void PreviewDialog::stopAndCleanUp()
{
  slotPlay(false);

  if (m_ui.cropCheckButton->isChecked()) m_ui.cropCheckButton->click();

  bool rememberLastPreviewFrame = m_inPreviewer || m_pSettingsManager->getRememberLastPreviewFrame();
  if (rememberLastPreviewFrame && (!scriptName().isEmpty()) && (m_frameExpected > -1)) {
    m_pSettingsManager->setLastPreviewFrame(m_frameExpected, m_inPreviewer);
    m_pSettingsManager->setLastPreviewTimestamp(m_frameTimestampExpected, m_inPreviewer);
  }
  // a jump asked for the old script does not carry over to the next one
  m_pendingJumpFrame = -1;
  m_frameShown = -1;
  m_framePixmap = QPixmap();
  m_frameImage = QImage();
  // Replace shown image with a blank one of the same dimension:
  // -helps to keep the scrolling position when refreshing the script;
  // -leaves the image blank on sudden error;
  // -creates a blinking effect indicating the script is being refreshed.
  int pixmapWidth = m_ui.previewArea->pixmapWidth();
  int pixmapHeight = m_ui.previewArea->pixmapHeight();
  QPixmap blackPixmap(pixmapWidth, pixmapHeight);
  blackPixmap.fill(Qt::black);
  m_ui.previewArea->setPixmap(blackPixmap);

  if (m_cpFrame) {
    Q_ASSERT(m_cpVSAPI);
    m_cpVSAPI->freeFrame(m_cpFrame);
    m_cpFrame = nullptr;
  }

  if (m_cpPreviewFrame) {
    Q_ASSERT(m_cpVSAPI);
    m_cpVSAPI->freeFrame(m_cpPreviewFrame);
    m_cpPreviewFrame = nullptr;
  }

  VSScriptProcessorDialog::stopAndCleanUp();
  m_audioCache.clear();
}

// END OF void PreviewDialog::stopAndCleanUp()
//==============================================================================

void PreviewDialog::moveEvent(QMoveEvent *a_pEvent)
{
  QDialog::moveEvent(a_pEvent);
  saveGeometryDelayed();
}

// END OF void PreviewDialog::moveEvent(QMoveEvent * a_pEvent)
//==============================================================================

void PreviewDialog::resizeEvent(QResizeEvent *a_pEvent)
{
  QDialog::resizeEvent(a_pEvent);
  saveGeometryDelayed();
}

// END OF void PreviewDialog::resizeEvent(QResizeEvent * a_pEvent)
//==============================================================================

void PreviewDialog::changeEvent(QEvent *a_pEvent)
{
  QDialog::changeEvent(a_pEvent);
  if (a_pEvent->type() == QEvent::WindowStateChange) {
    if (isMaximized())
      m_pSettingsManager->setPreviewDialogMaximized(true);
    else
      m_pSettingsManager->setPreviewDialogMaximized(false);
  }
  // coming back from the Windows display settings is the moment HDR may have been switched
  else if (a_pEvent->type() == QEvent::ActivationChange && isActiveWindow()) {
    if (updateHighBitDepthOutput() && !m_playing) requestShowFrame(m_frameExpected);
  }
}

// END OF void PreviewDialog::changeEvent(QEvent * a_pEvent)
//==============================================================================

void PreviewDialog::showEvent(QShowEvent *a_pEvent)
{
  QDialog::showEvent(a_pEvent);
  if (!m_screenChangeConnected && windowHandle()) {
    connect(windowHandle(), &QWindow::screenChanged, this, [this]() {
      if (updateHighBitDepthOutput() && !m_playing) requestShowFrame(m_frameExpected);
    });
    m_screenChangeConnected = true;
  }
  if (updateHighBitDepthOutput() && !m_playing) requestShowFrame(m_frameExpected);
}

// END OF void PreviewDialog::showEvent(QShowEvent * a_pEvent)
//==============================================================================

bool PreviewDialog::updateHighBitDepthOutput()
{
  HighBitDepthOutputMode mode = m_pSettingsManager->getHighBitDepthOutputMode();
  bool enabled = (mode == HighBitDepthOutputMode::ON);
  QString reason;
  if (mode == HighBitDepthOutputMode::AUTO) {
    DisplayCapabilities display = displayCapabilities(windowHandle());
    enabled = display.known && display.hdrActive && (display.bitsPerColor >= 10);
    reason = display.known ? tr(" (auto: HDR %1, %2 bit per color)").arg(display.hdrActive ? tr("on") : tr("off")).arg(display.bitsPerColor)
                           : tr(" (auto: display not detected)");
  }
  if (enabled == m_highBitDepthOutputActive) return false;

  m_highBitDepthOutputActive = enabled;
  m_ui.previewArea->setGpuDisplay(enabled);
  m_pVapourSynthScriptProcessor->setHighBitDepthOutput(enabled);
  // the new window starts empty: the current picture again, 10 bit frames follow from the processor
  setPreviewPixmap();
  emit signalWriteLogMessage(mtInformation, tr("10 bit preview output %1%2.").arg(enabled ? tr("on") : tr("off"), reason));
  return true;
}

// END OF bool PreviewDialog::updateHighBitDepthOutput()
//==============================================================================

void PreviewDialog::closeEvent(QCloseEvent *a_pEvent)
{
  m_pFramePropsPanel->setVisible(false);
  if (m_inPreviewer) {
    slotSaveGeometry();
    bool rememberLastPreviewFrame = m_inPreviewer || m_pSettingsManager->getRememberLastPreviewFrame();
    if (rememberLastPreviewFrame && (m_frameExpected > -1)) {
      m_pSettingsManager->setLastPreviewFrame(m_frameExpected, m_inPreviewer);
      m_pSettingsManager->setLastPreviewTimestamp(m_frameTimestampExpected, m_inPreviewer);
    }
    saveLastScrollBarPositions();

    reject();
  }
  VSScriptProcessorDialog::closeEvent(a_pEvent);
}

// END OF void PreviewDialog::closeEvent(QCloseEvent * a_pEvent)
//==============================================================================

void PreviewDialog::keyPressEvent(QKeyEvent *a_pEvent)
{
  // macOS reports the arrow keys with Qt::KeypadModifier
  Qt::KeyboardModifiers modifiers = a_pEvent->modifiers() & ~Qt::KeypadModifier;

  if (modifiers != Qt::NoModifier) {
    QDialog::keyPressEvent(a_pEvent);
    return;
  }

  if (!m_pVapourSynthScriptProcessor->isInitialized()) {
    QDialog::keyPressEvent(a_pEvent);
    return;
  }

  int key = a_pEvent->key();

  if (((key == Qt::Key_Left) || (key == Qt::Key_Down)) && (m_frameExpected > 0))
    slotShowFrame(m_frameExpected - 1, false);
  else if (((key == Qt::Key_Right) || (key == Qt::Key_Up)) && (m_frameExpected < (m_nodeInfo[m_outputIndex].numFrames() - 1)))
    slotShowFrame(m_frameExpected + 1, false);
  else if ((key == Qt::Key_PageDown) && (m_frameExpected > 0))
    slotShowFrame(std::max(0, m_frameExpected - m_bigFrameStep), true);
  else if ((key == Qt::Key_PageUp) && (m_frameExpected < (m_nodeInfo[m_outputIndex].numFrames() - 1))) {
    slotShowFrame(std::min(m_nodeInfo[m_outputIndex].numFrames() - 1, m_frameExpected + m_bigFrameStep), true);
  }
  else if (key == Qt::Key_Home)
    slotShowFrame(0, true);
  else if (key == Qt::Key_End)
    slotShowFrame(m_nodeInfo[m_outputIndex].numFrames() - 1, true);
  else if (key == Qt::Key_Escape)
    close();
  else
    QDialog::keyPressEvent(a_pEvent);
}

// END OF void PreviewDialog::keyPressEvent(QKeyEvent * a_pEvent)
//==============================================================================

void PreviewDialog::slotScriptTextChanged()
{
  m_scriptTextChanged = true;
  setTitle();
}

void PreviewDialog::slotReceiveFrame(int a_frameNumber, int a_outputIndex, const VSFrame *a_cpOutputFrame, const VSFrame *a_cpPreviewFrame)
{
  if (!a_cpOutputFrame) return;

  Q_ASSERT(m_cpVSAPI);
  // audio played along with the picture: copied out here, the ticket frees the frame after this slot
  if (a_outputIndex != m_outputIndex) {
    if (m_audioWithVideoActive && a_outputIndex == m_audioWithVideoIndex && a_frameNumber >= m_audioWithVideoNextWrite
        && a_frameNumber < m_audioWithVideoNextRequest) {
      if (m_audioWithVideoInFlight > 0) --m_audioWithVideoInFlight;
      m_audioWithVideoCache[a_frameNumber] = readAudioFrame(a_cpOutputFrame, &m_audioWithVideoFormat);
      slotFeedAudioWithVideo();
    }
    return;
  }
  const VSFrame *cpOutputFrame = m_cpVSAPI->addFrameRef(a_cpOutputFrame);
  const VSFrame *cpPreviewFrame = m_cpVSAPI->addFrameRef(a_cpPreviewFrame);

  if (m_playing) {
    Frame newFrame(a_frameNumber, a_outputIndex, cpOutputFrame, cpPreviewFrame);
    m_framesCache[m_outputIndex].push_back(newFrame);
    if (m_currentIsAudio && m_pAudioSink) {
      QByteArray audioData = readAudioFrame(a_cpOutputFrame, m_nodeInfo[m_outputIndex].getAsAudio());
      AudioFrame newAudioFrame(a_frameNumber, a_outputIndex, audioData);
      m_audioCache[a_frameNumber] = newAudioFrame;
      slotProcessAudioPlayQueue();
    }
    else
      slotProcessPlayQueue();
  }
  else {
    setCurrentFrame(cpOutputFrame, cpPreviewFrame);
    m_frameShown = a_frameNumber;
    if (m_frameShown == m_frameExpected) m_ui.frameStatusLabel->setPixmap(m_readyPixmap);
    applyPendingJump();
  }
}

// END OF void PreviewDialog::slotReceiveFrame(int a_frameNumber,
//		int a_outputIndex, const VSFrame * a_cpOutputFrame,
//		const VSFrame * a_cpPreviewFrame)
//==============================================================================

void PreviewDialog::slotFrameRequestDiscarded(int a_frameNumber, int a_outputIndex, const QString &a_reason)
{
  (void)a_reason;

  // a lost frame of the audio played along with the picture becomes silence, so the audio clock keeps running
  if (a_outputIndex != m_outputIndex) {
    if (m_audioWithVideoActive && a_outputIndex == m_audioWithVideoIndex && a_frameNumber >= m_audioWithVideoNextWrite
        && a_frameNumber < m_audioWithVideoNextRequest) {
      if (m_audioWithVideoInFlight > 0) --m_audioWithVideoInFlight;
      const int64_t samples = std::min<int64_t>(VS_AUDIO_FRAME_SAMPLES,
                                                m_audioWithVideoFormat.numSamples - int64_t(a_frameNumber) * VS_AUDIO_FRAME_SAMPLES);
      m_audioWithVideoCache[a_frameNumber] = QByteArray(int(std::max<int64_t>(samples, 0)) * m_sinkChannels * 2, 0);
    }
    return;
  }
  if (m_playing) { slotPlay(false); }
  else {
    if (a_frameNumber != m_frameExpected) return;

    if (m_frameShown == -1) {
      if (m_frameExpected == 0) {
        // Nowhere to roll back
        m_ui.frameNumberSlider->setFrame(0, false);
        m_ui.frameNumberSpinBox->setValue(0);
        m_ui.frameStatusLabel->setPixmap(m_errorPixmap);
      }
      else
        slotShowFrame(0, false);
      return;
    }

    setExpectedFrame(m_frameShown);
    m_ui.frameNumberSlider->setFrame(m_frameShown, false);
    m_ui.frameNumberSpinBox->setValue(m_frameShown);
    m_ui.frameStatusLabel->setPixmap(m_readyPixmap);
    applyPendingJump();
  }
}

// END OF void PreviewDialog::slotFrameRequestDiscarded(int a_frameNumber,
//		int a_outputIndex, const QString & a_reason)
//==============================================================================

void PreviewDialog::slotShowFrame(int a_frameNumber, bool a_refreshCache)
{
  if ((m_frameShown == a_frameNumber) && (!m_frameImage.isNull())) return;

  static bool requestingFrame = false;
  if (requestingFrame) return;
  requestingFrame = true;

  // a jump during playback restarts playback, and the audio with it, at the new frame
  if (m_playing) {
    const int numFrames = m_nodeInfo[m_outputIndex].numFrames();
    if (a_frameNumber >= 0 && a_frameNumber < numFrames) {
      slotPlay(false);
      // an audio output keeps its sink across play and pause: the queued audio goes, so it does not overlap the jump
      if (m_currentIsAudio && m_pAudioSink) {
        m_pAudioSink->reset();
        m_pAudioIODevice = m_pAudioSink->start();
      }
      m_frameShown = a_frameNumber - 1;
      slotPlay(true);
    }
    requestingFrame = false;
    return;
  }

  if (a_refreshCache) {
    int frameDiff = m_frameShown - a_frameNumber;
    if (frameDiff < 0) frameDiff = -frameDiff;
    if (frameDiff > 10 && m_usedCacheRatio > 0.75) { m_pVapourSynthScriptProcessor->clearCoreCaches(); }
  }

  m_ui.frameNumberSpinBox->setValue(a_frameNumber);
  m_ui.frameNumberSlider->setFrame(a_frameNumber, a_refreshCache);

  bool requested = requestShowFrame(a_frameNumber);
  if (requested) {
    setExpectedFrame(a_frameNumber);
    m_ui.frameStatusLabel->setPixmap(m_busyPixmap);
  }
  else {
    m_ui.frameNumberSpinBox->setValue(m_frameExpected);
    m_ui.frameNumberSlider->setFrame(m_frameExpected, a_refreshCache);
  }

  requestingFrame = false;
}
// END OF void PreviewDialog::slotShowFrame(int a_frameNumber, bool a_refreshCache)
//==============================================================================

void PreviewDialog::slotSaveSnapshot()
{
  if ((m_frameShown < 0) || m_frameImage.isNull()) return;

  if (!m_nodeInfo[m_outputIndex].isVideo()) return;

  static std::map<QString, QString> extensionToFilterMap = {
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {"png",
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               tr(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 "PNG image (*.png)")},
  };

  QString fileExtension = m_pSettingsManager->getLastSnapshotExtension();

  QList<QByteArray> supportedFormats = QImageWriter::supportedImageFormats();
  bool webpSupported = (supportedFormats.indexOf("webp") > -1);

  if (webpSupported) extensionToFilterMap["webp"] = tr("WebP image (*.webp)");

  QString currScriptName = scriptName();
  bool currScriptNotSaved = currScriptName.isEmpty();

  // Parse the template
  QString snapshotTemplate = m_pSettingsManager->getSnapshotTemplate();
  if (!currScriptNotSaved) {
    std::
      vector<vsedit::VariableToken>
        variables = {
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                    {"{f}",
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     tr(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       "script file path"),
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     [&]()
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     {
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       return currScriptName;
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     }},

                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                    {"{d}",
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     tr(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       "script file directory"),
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     [&]()
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     {
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       QFileInfo
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                         file(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                           currScriptName);
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       return QDir::
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                         toNativeSeparators(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                           file
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                             .path());
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     }},

                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                    {"{n}",
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     tr(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       "script file name"),
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     [&]()
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     {
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       QFileInfo
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                         file(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                           currScriptName);
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       return file
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                         .completeBaseName();
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     }},

                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                    {"{o}",
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     tr(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       "output index"),
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     [&]()
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     {
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       return QString::
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                         number(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                           m_outputIndex);
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     }},

                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                    {"{i}",
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     tr(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       "frame number"),
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     [&]()
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     {
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       return QString::
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                         number(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                           m_frameShown);
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     }},

                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                    {"{t}",
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     tr(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       "timestamp"),
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     [&]()
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     {
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       if (
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                         m_fpsDen
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                           == 0
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                         || m_fpsNum
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              == 0)
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                         return QString();
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       QString
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                         timeStr
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                         = vsedit::
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                             timeToString(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               (double)
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                   m_frameShown
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 / m_fpsNum
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 * m_fpsDen,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               true)
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               .replace(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 ":",
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 ".");
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       return timeStr;
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     }},

                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                    {"{nm}",
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     tr(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       "clip name"),
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     [&]()
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     {
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       return m_clipName;
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     }},

                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                    {"{sc}",
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     tr(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       "scene name"),
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     [&]()
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     {
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       return m_sceneName;
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     }},
        };

    for (const vsedit::VariableToken &var : variables) { snapshotTemplate = snapshotTemplate.replace(var.token, var.evaluate()); }
  }

  bool silentSnapshot = m_pSettingsManager->getSilentSnapshot();

  QString snapshotFilePath = snapshotTemplate;
  if (snapshotFilePath.isEmpty()) silentSnapshot = false;
  if (currScriptNotSaved || snapshotFilePath.isEmpty()) {
    snapshotFilePath = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    snapshotFilePath += QString("/%1-%2").arg(QString::number(m_frameShown), QString::number(m_outputIndex));
    snapshotFilePath += fileExtension;
  }

  QStringList saveFormatsList;
  for (const std::pair<const QString, QString> &pair : extensionToFilterMap) saveFormatsList << pair.second;

  QString selectedFilter = extensionToFilterMap[fileExtension];

  if (currScriptNotSaved || !silentSnapshot) {
    snapshotFilePath
      = QFileDialog::getSaveFileName(this, tr("Save frame as image"), snapshotFilePath, saveFormatsList.join(";;"), &selectedFilter);
  }

  QFileInfo fileInfo(snapshotFilePath);
  QString suffix = fileInfo.suffix().toLower();

  QByteArray format("png");
  if ((suffix == "webp") && webpSupported)
    format = "webp";
  else if (silentSnapshot && suffix != "png")
    snapshotFilePath += ".png";
  if (!snapshotFilePath.isEmpty()) {
    bool success = framePixmap()
                     .save(snapshotFilePath, format, format == "webp" ? 100 : m_pSettingsManager->getPNGSnapshotCompressionLevel());
    if (success)
      m_pSettingsManager->setLastSnapshotExtension(suffix);
    else {
      QMessageBox::critical(this, tr("Image save error"), tr("Error while saving image ") + snapshotFilePath);
    }
  }
}

// END OF void PreviewDialog::slotSaveSnapshot()
//==============================================================================

void PreviewDialog::slotToggleZoomPanelVisible(bool a_zoomPanelVisible)
{
  m_ui.zoomPanel->setVisible(a_zoomPanelVisible);
  m_pSettingsManager->setZoomPanelVisible(a_zoomPanelVisible);
}

// END OF void PreviewDialog::slotToggleZoomPanelVisible(
//		bool a_zoomPanelVisible)
//==============================================================================

void PreviewDialog::slotZoomModeChanged()
{
  static bool changingZoomMode = false;
  if (changingZoomMode) return;
  changingZoomMode = true;

  ZoomMode zoomMode = (ZoomMode)m_ui.zoomModeComboBox->currentData().toInt();

  QObject *pSender = sender();
  if (pSender == m_ui.zoomModeComboBox) {
    for (QAction *pAction : m_pActionGroupZoomModes->actions()) {
      ZoomMode actionZoomMode = m_actionIDToZoomModeMap[pAction->data().toString()];
      if (actionZoomMode == zoomMode) {
        pAction->setChecked(true);
        break;
      }
    }
  }
  else {
    // If signal wasn't sent by combo box - presume it was sent by action.
    QAction *pSenderAction = qobject_cast<QAction *>(pSender);
    zoomMode = m_actionIDToZoomModeMap[pSenderAction->data().toString()];
    int zoomModeIndex = m_ui.zoomModeComboBox->findData((int)zoomMode);
    m_ui.zoomModeComboBox->setCurrentIndex(zoomModeIndex);
  }

  updatePreviewSize();
  setPreviewPixmap();
  bool fixedRatio(zoomMode == ZoomMode::FixedRatio);
  m_ui.zoomRatioSpinBox->setEnabled(fixedRatio);
  bool noZoom = (zoomMode == ZoomMode::NoZoom);
  m_ui.scaleModeComboBox->setEnabled(!noZoom);
  m_pMenuZoomScaleModes->setEnabled(!noZoom);
  m_pSettingsManager->setZoomMode(zoomMode);

  changingZoomMode = false;
}

// END OF void PreviewDialog::slotZoomModeChanged()
//==============================================================================

void PreviewDialog::slotZoomRatioChanged(double a_zoomRatio)
{
  updatePreviewSize();
  setPreviewPixmap();
  m_pSettingsManager->setZoomRatio(a_zoomRatio);
}

// END OF void PreviewDialog::slotZoomRatioChanged(double a_zoomRatio)
//==============================================================================

void PreviewDialog::slotScaleModeChanged()
{
  static bool changingScaleMode = false;
  if (changingScaleMode) return;
  changingScaleMode = true;

  Qt::TransformationMode scaleMode = (Qt::TransformationMode)m_ui.scaleModeComboBox->currentData().toInt();

  QObject *pSender = sender();
  if (pSender == m_ui.scaleModeComboBox) {
    for (QAction *pAction : m_pActionGroupZoomScaleModes->actions()) {
      Qt::TransformationMode actionScaleMode = m_actionIDToZoomScaleModeMap[pAction->data().toString()];
      if (actionScaleMode == scaleMode) {
        pAction->setChecked(true);
        break;
      }
    }
  }
  else {
    // If signal wasn't sent by combo box - presume it was sent by action.
    QAction *pSenderAction = qobject_cast<QAction *>(pSender);
    scaleMode = m_actionIDToZoomScaleModeMap[pSenderAction->data().toString()];
    int scaleModeIndex = m_ui.scaleModeComboBox->findData((int)scaleMode);
    m_ui.scaleModeComboBox->setCurrentIndex(scaleModeIndex);
  }

  m_ui.zoomRatioSpinBox->setScaleMode(scaleMode);
  setPreviewPixmap();
  m_pSettingsManager->setScaleMode(scaleMode);

  changingScaleMode = false;
}

// END OF void PreviewDialog::slotScaleModeChanged()
//==============================================================================

void PreviewDialog::slotToggleCropPanelVisible(bool a_cropPanelVisible)
{
  m_ui.cropPanel->setVisible(a_cropPanelVisible);
  updatePreviewSize();
  setPreviewPixmap();
}

// END OF void PreviewDialog::slotToggleCropPanelVisible(
//		bool a_cropPanelVisible)
//==============================================================================

void PreviewDialog::slotCropModeChanged()
{
  CropMode cropMode = (CropMode)m_ui.cropModeComboBox->currentData().toInt();
  if (cropMode == CropMode::Absolute) {
    m_ui.cropWidthSpinBox->setEnabled(true);
    m_ui.cropHeightSpinBox->setEnabled(true);
    m_ui.cropRightSpinBox->setEnabled(false);
    m_ui.cropBottomSpinBox->setEnabled(false);
  }
  else {
    m_ui.cropWidthSpinBox->setEnabled(false);
    m_ui.cropHeightSpinBox->setEnabled(false);
    m_ui.cropRightSpinBox->setEnabled(true);
    m_ui.cropBottomSpinBox->setEnabled(true);
  }

  m_pSettingsManager->setCropMode(cropMode);
}

// END OF void PreviewDialog::slotCropModeChanged()
//==============================================================================

void PreviewDialog::slotCropLeftValueChanged(int a_value)
{
  BEGIN_CROP_VALUES_CHANGE

  const VSVideoInfo *vi = m_nodeInfo[m_outputIndex].getAsVideo();
  if (!vi) {
    END_CROP_VALUES_CHANGE
    return;
  }

  int remainder = vi->width - a_value;
  m_ui.cropWidthSpinBox->setMaximum(remainder);
  m_ui.cropRightSpinBox->setMaximum(remainder - 1);

  CropMode cropMode = (CropMode)m_ui.cropModeComboBox->currentData().toInt();
  if (cropMode == CropMode::Absolute) {
    if (m_ui.cropWidthSpinBox->value() > remainder) m_ui.cropWidthSpinBox->setValue(remainder);
    m_ui.cropRightSpinBox->setValue(remainder - m_ui.cropWidthSpinBox->value());
  }
  else {
    if (m_ui.cropRightSpinBox->value() > remainder - 1) m_ui.cropRightSpinBox->setValue(remainder - 1);
    m_ui.cropWidthSpinBox->setValue(remainder - m_ui.cropRightSpinBox->value());
  }

  recalculateCropMods();

  setPreviewPixmap();

  m_ui.previewArea->slotScrollLeft();

  END_CROP_VALUES_CHANGE
}

// END OF void PreviewDialog::slotCropLeftValueChanged(int a_value)
//==============================================================================

void PreviewDialog::slotCropTopValueChanged(int a_value)
{
  BEGIN_CROP_VALUES_CHANGE

  const VSVideoInfo *vi = m_nodeInfo[m_outputIndex].getAsVideo();
  if (!vi) {
    END_CROP_VALUES_CHANGE
    return;
  }

  int remainder = vi->height - a_value;
  m_ui.cropHeightSpinBox->setMaximum(remainder);
  m_ui.cropBottomSpinBox->setMaximum(remainder - 1);

  CropMode cropMode = (CropMode)m_ui.cropModeComboBox->currentData().toInt();
  if (cropMode == CropMode::Absolute) {
    if (m_ui.cropHeightSpinBox->value() > remainder) m_ui.cropHeightSpinBox->setValue(remainder);
    m_ui.cropBottomSpinBox->setValue(remainder - m_ui.cropHeightSpinBox->value());
  }
  else {
    if (m_ui.cropBottomSpinBox->value() > remainder - 1) m_ui.cropBottomSpinBox->setValue(remainder - 1);
    m_ui.cropHeightSpinBox->setValue(remainder - m_ui.cropBottomSpinBox->value());
  }

  recalculateCropMods();

  setPreviewPixmap();

  m_ui.previewArea->slotScrollTop();

  END_CROP_VALUES_CHANGE
}

// END OF void PreviewDialog::slotCropTopValueChanged(int a_value)
//==============================================================================

void PreviewDialog::slotCropWidthValueChanged(int a_value)
{
  BEGIN_CROP_VALUES_CHANGE

  const VSVideoInfo *vi = m_nodeInfo[m_outputIndex].getAsVideo();
  if (!vi) {
    END_CROP_VALUES_CHANGE
    return;
  }

  m_ui.cropRightSpinBox->setValue(vi->width - m_ui.cropLeftSpinBox->value() - a_value);

  recalculateCropMods();

  setPreviewPixmap();

  m_ui.previewArea->slotScrollRight();

  END_CROP_VALUES_CHANGE
}

// END OF void PreviewDialog::slotCropWidthValueChanged(int a_value)
//==============================================================================

void PreviewDialog::slotCropHeightValueChanged(int a_value)
{
  BEGIN_CROP_VALUES_CHANGE

  const VSVideoInfo *vi = m_nodeInfo[m_outputIndex].getAsVideo();
  if (!vi) {
    END_CROP_VALUES_CHANGE
    return;
  }

  m_ui.cropBottomSpinBox->setValue(vi->height - m_ui.cropTopSpinBox->value() - a_value);

  recalculateCropMods();

  setPreviewPixmap();

  m_ui.previewArea->slotScrollBottom();

  END_CROP_VALUES_CHANGE
}

// END OF void PreviewDialog::slotCropHeightValueChanged(int a_value)
//==============================================================================

void PreviewDialog::slotCropRightValueChanged(int a_value)
{
  BEGIN_CROP_VALUES_CHANGE

  const VSVideoInfo *vi = m_nodeInfo[m_outputIndex].getAsVideo();
  if (!vi) {
    END_CROP_VALUES_CHANGE
    return;
  }

  m_ui.cropWidthSpinBox->setValue(vi->width - m_ui.cropLeftSpinBox->value() - a_value);

  recalculateCropMods();

  setPreviewPixmap();

  m_ui.previewArea->slotScrollRight();

  END_CROP_VALUES_CHANGE
}

// END OF void PreviewDialog::slotCropRightValueChanged(int a_value)
//==============================================================================

void PreviewDialog::slotCropBottomValueChanged(int a_value)
{
  BEGIN_CROP_VALUES_CHANGE

  const VSVideoInfo *vi = m_nodeInfo[m_outputIndex].getAsVideo();
  if (!vi) {
    END_CROP_VALUES_CHANGE
    return;
  }

  m_ui.cropHeightSpinBox->setValue(vi->height - m_ui.cropTopSpinBox->value() - a_value);

  recalculateCropMods();

  setPreviewPixmap();

  m_ui.previewArea->slotScrollBottom();

  END_CROP_VALUES_CHANGE
}

// END OF void PreviewDialog::slotCropBottomValueChanged(int a_value)
//==============================================================================

void PreviewDialog::slotCropZoomRatioValueChanged(int a_cropZoomRatio)
{
  m_pSettingsManager->setCropZoomRatio(a_cropZoomRatio);
  setPreviewPixmap();
}

// END OF void PreviewDialog::slotCropZoomRatioValueChanged(int a_cropZoomRatio)
//==============================================================================

void PreviewDialog::slotPasteCropSnippetIntoScript()
{
  if (m_inPreviewer) return;
  if (!m_ui.cropPanel->isVisible()) return;

  CropMode cropMode = (CropMode)m_ui.cropModeComboBox->currentData().toInt();
  QString cropString;

  if (cropMode == CropMode::Absolute) {
    cropString = QString(
                   "***CLIP*** = core.std.CropAbs"
                   "(***CLIP***, x=%1, y=%2, width=%3, height=%4)")
                   .arg(m_ui.cropLeftSpinBox->value())
                   .arg(m_ui.cropTopSpinBox->value())
                   .arg(m_ui.cropWidthSpinBox->value())
                   .arg(m_ui.cropHeightSpinBox->value());
  }
  else {
    cropString = QString(
                   "***CLIP*** = core.std.CropRel"
                   "(***CLIP***, left=%1, top=%2, right=%3, bottom=%4)")
                   .arg(m_ui.cropLeftSpinBox->value())
                   .arg(m_ui.cropTopSpinBox->value())
                   .arg(m_ui.cropRightSpinBox->value())
                   .arg(m_ui.cropBottomSpinBox->value());
  }

  emit signalPasteIntoScriptAtNewLine(cropString);
}

// END OF void PreviewDialog::slotPasteCropSnippetIntoScript()
//==============================================================================

void PreviewDialog::slotCallAdvancedSettingsDialog() { m_pAdvancedSettingsDialog->slotCall(); }

// END OF void PreviewDialog::slotCallAdvancedSettingsDialog()
//==============================================================================

void PreviewDialog::slotToggleTimeLinePanelVisible(bool a_timeLinePanelVisible)
{
  m_ui.timeLinePanel->setVisible(a_timeLinePanelVisible);
  m_pSettingsManager->setTimeLinePanelVisible(a_timeLinePanelVisible);
}

// END OF void PreviewDialog::slotToggleTimeLinePanelVisible(
//		bool a_timeLinePanelVisible)
//==============================================================================

void PreviewDialog::slotTimeLineModeChanged()
{
  static bool changingTimeLineMode = false;
  if (changingTimeLineMode) return;
  changingTimeLineMode = true;

  TimeLineSlider::DisplayMode timeLineMode = (TimeLineSlider::DisplayMode)m_ui.timeLineModeComboBox->currentData().toInt();

  QObject *pSender = sender();
  if (pSender == m_ui.timeLineModeComboBox) {
    for (QAction *pAction : m_pActionGroupTimeLineModes->actions()) {
      TimeLineSlider::DisplayMode actionTimeLineMode = m_actionIDToTimeLineModeMap[pAction->data().toString()];
      if (actionTimeLineMode == timeLineMode) {
        pAction->setChecked(true);
        break;
      }
    }
  }
  else {
    // If signal wasn't sent by combo box - presume it was sent by action.
    QAction *pSenderAction = qobject_cast<QAction *>(pSender);
    timeLineMode = m_actionIDToTimeLineModeMap[pSenderAction->data().toString()];
    int timeLineModeIndex = m_ui.timeLineModeComboBox->findData((int)timeLineMode);
    m_ui.timeLineModeComboBox->setCurrentIndex(timeLineModeIndex);
  }

  m_ui.frameNumberSlider->setDisplayMode(timeLineMode);
  m_pSettingsManager->setTimeLineMode(timeLineMode);

  changingTimeLineMode = false;
}

// END OF void PreviewDialog::slotTimeLineModeChanged()
//==============================================================================

void PreviewDialog::slotTimeStepChanged(const QTime &a_time) { m_pSettingsManager->setTimeStep(vsedit::qtimeToSeconds(a_time)); }

// END OF void PreviewDialog::slotTimeStepChanged(const QTime & a_time)
//==============================================================================

void PreviewDialog::slotTimeStepForward()
{
  double step = vsedit::qtimeToSeconds(m_ui.timeStepEdit->time());
  m_ui.frameNumberSlider->slotStepBySeconds(step);
}

// END OF void PreviewDialog::slotTimeStepForward()
//==============================================================================

void PreviewDialog::slotTimeStepBack()
{
  double step = vsedit::qtimeToSeconds(m_ui.timeStepEdit->time());
  m_ui.frameNumberSlider->slotStepBySeconds(-step);
}

// END OF void PreviewDialog::slotTimeStepBack()
//==============================================================================

void PreviewDialog::slotSettingsChanged()
{
  QKeySequence hotkey;
  for (QAction *pAction : m_settableActionsList) {
    hotkey = m_pSettingsManager->getHotkey(pAction->data().toString());
    pAction->setShortcut(hotkey);
  }

  m_alwaysKeepCurrentFrame = m_pSettingsManager->getAlwaysKeepCurrentFrame();

  m_ui.frameNumberSlider->setUpdatesEnabled(false);

  QFont sliderLabelsFont = m_pSettingsManager->getTextFormat(TEXT_FORMAT_ID_TIMELINE).font();
  m_ui.frameNumberSlider->setLabelsFont(sliderLabelsFont);

  QColor bookmarksColor = m_pSettingsManager->getColor(COLOR_ID_TIMELINE_BOOKMARKS);
  m_ui.frameNumberSlider->setColor(TimeLineSlider::Bookmark, bookmarksColor);

  m_ui.frameNumberSlider->setUpdatesEnabled(true);
}

// END OF void PreviewDialog::slotSettingsChanged()
//==============================================================================

void PreviewDialog::slotPreviewAreaSizeChanged()
{
  ZoomMode zoomMode = (ZoomMode)m_ui.zoomModeComboBox->currentData().toInt();
  if (zoomMode != ZoomMode::FitToFrame) return;
  updatePreviewSize();
  setPreviewPixmap();
}

// END OF void PreviewDialog::slotPreviewAreaSizeChanged()
//==============================================================================

void PreviewDialog::slotPreviewAreaCtrlWheel(QPoint a_angleDelta)
{
  if (m_currentIsAudio && m_pAudioSink) {
    int deltaY = a_angleDelta.y();
    m_audioVolume = m_pAudioSink->volume();
    if (deltaY > 0) {
      m_audioVolume += 0.1;
      m_pAudioSink->setVolume(m_audioVolume);
    }
    else if (deltaY < 0) {
      m_audioVolume -= 0.1;
      m_pAudioSink->setVolume(m_audioVolume);
    }
    return;
  }
  ZoomMode zoomMode = (ZoomMode)m_ui.zoomModeComboBox->currentData().toInt();
  int deltaY = a_angleDelta.y();

  if (m_ui.cropCheckButton->isChecked()) {
    if (deltaY > 0)
      m_ui.cropZoomRatioSpinBox->stepBy(1);
    else if (deltaY < 0)
      m_ui.cropZoomRatioSpinBox->stepBy(-1);
  }
  else if (zoomMode == ZoomMode::FixedRatio) {
    if (deltaY > 0)
      m_ui.zoomRatioSpinBox->stepBy(1);
    else if (deltaY < 0)
      m_ui.zoomRatioSpinBox->stepBy(-1);
  }
}

// END OF void PreviewDialog::slotPreviewAreaCtrlWheel(QPoint a_angleDelta)
//==============================================================================

void PreviewDialog::slotPreviewAreaMouseMiddleButtonReleased()
{
  if (m_ui.cropCheckButton->isChecked()) return;

  int zoomModeIndex = m_ui.zoomModeComboBox->currentIndex();
  zoomModeIndex++;
  if (zoomModeIndex >= m_ui.zoomModeComboBox->count()) zoomModeIndex = 0;
  m_ui.zoomModeComboBox->setCurrentIndex(zoomModeIndex);
}

// END OF void PreviewDialog::slotPreviewAreaMouseMiddleButtonReleased()
//==============================================================================

void PreviewDialog::slotPreviewAreaMouseRightButtonReleased() { m_pPreviewContextMenu->popup(QCursor::pos()); }

// END OF void PreviewDialog::slotPreviewAreaMouseRightButtonReleased()
//==============================================================================

void PreviewDialog::slotPreviewAreaMouseOverPoint(double a_pX, double a_pY)
{
  if (!m_cpFrame) return;

  if (m_cpVSAPI->getFrameType(m_cpFrame) == mtAudio) return;

  if (!m_pStatusBarWidget->colorPickerVisible()) return;

  double value1 = 0.0;
  double value2 = 0.0;
  double value3 = 0.0;
  int preview_values[3] = {0, 0, 0};

  size_t frameX = 0;
  size_t frameY = 0;

  double zoomRatio;

  int width = m_cpVSAPI->getFrameWidth(m_cpFrame, 0);
  int height = m_cpVSAPI->getFrameHeight(m_cpFrame, 0);
  const VSVideoFormat *cpFormat = m_cpVSAPI->getVideoFrameFormat(m_cpFrame);

  if (m_ui.cropPanel->isVisible()) {
    zoomRatio = m_ui.cropZoomRatioSpinBox->value();
    int cropLeft = m_ui.cropLeftSpinBox->value();
    int cropTop = m_ui.cropTopSpinBox->value();
    int cropWidth = m_ui.cropWidthSpinBox->value();
    int cropHeight = m_ui.cropHeightSpinBox->value();
    frameX = (size_t)(a_pX * m_devicePixelRatio / zoomRatio + cropLeft);
    frameY = (size_t)(a_pY * m_devicePixelRatio / zoomRatio + cropTop);
    if (frameX >= (size_t)(cropLeft + cropWidth) || frameY >= (size_t)(cropTop + cropHeight)) return;
  }
  else {
    ZoomMode zoomMode = (ZoomMode)m_ui.zoomModeComboBox->currentData().toInt();
    if (zoomMode == ZoomMode::NoZoom) { zoomRatio = 1.0; }
    else if (zoomMode == ZoomMode::FixedRatio) {
      zoomRatio = m_ui.zoomRatioSpinBox->value();
    }
    else {
      if (m_frameImage.isNull()) {
        m_pStatusBarWidget->setColorPickerString(QString());
        return;
      }
      QRect previewRect = m_ui.previewArea->geometry();
      int cropSize = m_ui.previewArea->frameWidth() * 2;
      int frameWidth = previewRect.width() * m_devicePixelRatio - cropSize;
      int frameHeight = previewRect.height() * m_devicePixelRatio - cropSize;
      const QSize shown = sarFrameSize(nativeFrameSize());
      double scaleW = (double)frameWidth / shown.width();
      double scaleH = (double)frameHeight / shown.height();
      zoomRatio = scaleW < scaleH ? scaleW : scaleH;
    }
    if (zoomRatio <= 0) return;
    // a sample aspect ratio stretches one axis more than the other: back to picture pixels per axis
    const QSize native = nativeFrameSize();
    const QSize shown = sarFrameSize(native);
    const double zoomX = zoomRatio * double(shown.width()) / double(native.width());
    const double zoomY = zoomRatio * double(shown.height()) / double(native.height());
    frameX = (size_t)(a_pX * m_devicePixelRatio / zoomX);
    frameY = (size_t)(a_pY * m_devicePixelRatio / zoomY);
    if ((frameX >= (size_t)width) || (frameY >= (size_t)height)) return;
  }

  value1 = valueAtPoint(frameX, frameY, 0);
  if (cpFormat->numPlanes > 1) value2 = valueAtPoint(frameX, frameY, 1);
  if (cpFormat->numPlanes > 2) value3 = valueAtPoint(frameX, frameY, 2);

  previewValueAtPoint(frameX, frameY, preview_values);

  QString l1("1");
  QString l2("2");
  QString l3("3");

  int colorFamily = m_nodeInfo[m_outputIndex].getAsVideo()->format.colorFamily;

  if (colorFamily == cfYUV) {
    l1 = "Y";
    l2 = "U";
    l3 = "V";
  }
  else if (colorFamily == cfRGB) {
    l1 = "R";
    l2 = "G";
    l3 = "B";
  }

  QString colorString;

  if (colorFamily == cfGray)
    colorString = QString("Video: G:%1").arg(value1);
  else {
    colorString = QString("Video: %1:%2|%3:%4|%5:%6").arg(l1).arg(value1).arg(l2).arg(value2).arg(l3).arg(value3);
  }

  QString coordString = QString("    Position: X:%1|Y:%2").arg(frameX).arg(frameY);

  QString dispString = QString("    Display: R:%1|G:%2|B:%3").arg(preview_values[0]).arg(preview_values[1]).arg(preview_values[2]);

  m_pStatusBarWidget->setColorPickerString(colorString + coordString + dispString);
}

// END OF void PreviewDialog::slotPreviewAreaMouseOverPoint(float a_normX,
//		float a_normY)
//==============================================================================

void PreviewDialog::slotFrameToClipboard()
{
  if (m_frameImage.isNull()) return;

  QClipboard *pClipboard = QApplication::clipboard();
  pClipboard->setPixmap(framePixmap());
}

// END OF void PreviewDialog::slotFrameToClipboard()
//==============================================================================

void PreviewDialog::slotAdvancedSettingsChanged()
{
  m_pVapourSynthScriptProcessor->slotResetSettings();
  updateHighBitDepthOutput();
  if (!m_playing) requestShowFrame(m_frameExpected);
}

// END OF void PreviewDialog::slotAdvancedSettingsChanged()
//==============================================================================

void PreviewDialog::slotToggleColorPicker(bool a_colorPickerVisible)
{
  m_pStatusBarWidget->setColorPickerVisible(a_colorPickerVisible);
  m_pSettingsManager->setColorPickerVisible(a_colorPickerVisible);
}

// END OF void PreviewDialog::slotToggleColorPicker(bool a_colorPickerVisible)
//==============================================================================

void PreviewDialog::slotSetPlayFPSLimit()
{
  double limit = m_ui.playFpsLimitSpinBox->value();
  if (limit < 1e-3) limit = 1e-3;
  m_nativePlaybackRate = false;
  PlayFPSLimitMode mode = m_currentIsAudio ? PlayFPSLimitMode::FromVideo :
                                           (PlayFPSLimitMode)m_ui.playFpsLimitModeComboBox->currentData().toInt();
  if (mode == PlayFPSLimitMode::NoLimit)
    m_secondsBetweenFrames = 0.0;
  else if (mode == PlayFPSLimitMode::Custom)
    m_secondsBetweenFrames = 1.0 / limit;
  else if (mode == PlayFPSLimitMode::FromVideo) {
    if (m_fpsDen == 0 || m_fpsNum == 0) {
      m_nativePlaybackRate = true;
      m_secondsBetweenFrames = 0.0;
    }
    else {
      m_secondsBetweenFrames = 1.0 / m_fpsNum * m_fpsDen;
    }
  }
  else
    Q_ASSERT(false);

  if (m_currentIsAudio) return;
  m_pSettingsManager->setPlayFPSLimitMode(mode);
  m_pSettingsManager->setPlayFPSLimit(limit);
}

// END OF void PreviewDialog::void slotSetPlayFPSLimit()
//==============================================================================

void PreviewDialog::slotPlay(bool a_play)
{
  // nothing to play while the previous script is freed for one that waits
  if (a_play && m_deferredPreview) {
    m_pActionPlay->setChecked(false);
    return;
  }
  if (m_playing == a_play) return;

  m_playing = a_play;
  m_pActionPlay->setChecked(m_playing);

  if (m_playing) {
    m_ui.outputIndexComboBox->setEnabled(false);
    m_pActionPlay->setIcon(m_iconPause);
    m_lastFrameRequestedForPlay = m_frameShown;
    m_pVapourSynthScriptProcessor->setPreviewSize(previewSizeForDisplay());
    if (m_currentIsAudio && m_pAudioSink)
      slotProcessAudioPlayQueue();
    else {
      const int numFrames = m_nodeInfo[m_outputIndex].numFrames();
      if (!m_currentIsAudio && m_audioWithVideo && numFrames > 0) startAudioWithVideo((m_frameShown + 1) % numFrames);
      slotProcessPlayQueue();
    }
  }
  else {
    clearFramesCache();
    m_audioCache.clear();
    stopAudioWithVideo();
    m_pVapourSynthScriptProcessor->flushFrameTicketsQueue();
    m_ui.outputIndexComboBox->setEnabled(true);
    m_pActionPlay->setIcon(m_iconPlay);
    setTitle();
  }
}

// END OF void PreviewDialog::slotPlay(bool a_play)
//==============================================================================

void PreviewDialog::slotProcessPlayQueue()
{
  if (!m_playing) return;

  if (m_processingPlayQueue) return;
  m_processingPlayQueue = true;

  const VSVideoInfo *vi = m_nodeInfo[m_outputIndex].getAsVideo();
  if (!vi) return;

  int nextFrame = (m_frameShown + 1) % vi->numFrames;
  Frame referenceFrame(nextFrame, m_outputIndex, nullptr);

  if (m_audioWithVideoActive) {
    // far behind the audio: carry on where the audio is instead of drifting further
    const double clock = audioWithVideoClock();
    const double behind = clock - double(nextFrame - m_audioWithVideoStartFrame) * m_fpsDen / m_fpsNum;
    if (m_audioWithVideoActive && behind > 0.5) {
      const int target = m_audioWithVideoStartFrame + int(clock * m_fpsNum / m_fpsDen) + int(m_maxThreads);
      if (target > nextFrame && target < vi->numFrames) {
        m_frameShown = target - 1;
        if (m_lastFrameRequestedForPlay < m_frameShown) m_lastFrameRequestedForPlay = m_frameShown;
        nextFrame = target;
        referenceFrame.number = nextFrame;
      }
    }
  }
  dropStaleFramesForPlay(nextFrame, vi->numFrames);

  while (!m_framesCache[m_outputIndex].empty()) {
    std::list<Frame>::const_iterator it
      = std::find(m_framesCache[m_outputIndex].begin(), m_framesCache[m_outputIndex].end(), referenceFrame);

    if (it == m_framesCache[m_outputIndex].end()) break;

    if (m_nativePlaybackRate) {
      Q_ASSERT(m_cpVSAPI);
      const VSMap *frameProps = m_cpVSAPI->getFramePropertiesRO(it->cpOutputFrame);
      int err_num, err_den;
      int64_t durNum = m_cpVSAPI->mapGetInt(frameProps, "_DurationNum", 0, &err_num);
      int64_t durDen = m_cpVSAPI->mapGetInt(frameProps, "_DurationDen", 0, &err_den);
      if (err_num || err_den || durNum <= 0 || durDen <= 0) {
        // Fallback to custom
        double limit = m_ui.playFpsLimitSpinBox->value();
        if (limit < 1e-3) limit = 1e-3;
        m_secondsBetweenFrames = 1.0 / limit;
      }
      else
        m_secondsBetweenFrames = (double)durNum / (double)durDen;
    }
    double secondsToNextFrame;
    // with audio along, the picture follows the audio clock
    if (m_audioWithVideoActive)
      secondsToNextFrame = double(nextFrame - m_audioWithVideoStartFrame) * m_fpsDen / m_fpsNum - audioWithVideoClock();
    else
    {
      hr_time_point now = hr_clock::now();
      double passed = duration_to_double(now - m_lastFrameShowTime);
      secondsToNextFrame = m_secondsBetweenFrames - passed;
    }
    if (secondsToNextFrame > 0) {
      int millisecondsToNextFrame = std::ceil(secondsToNextFrame * 1000);
      m_pPlayTimer->start(millisecondsToNextFrame);
      break;
    }

    setCurrentFrame(it->cpOutputFrame, it->cpPreviewFrame);
    // the next frame is due one period after this one was due, not after it was drawn; far behind, the schedule restarts now
    const hr_time_point now = hr_clock::now();
    const hr_time_point due = m_lastFrameShowTime + std::chrono::duration_cast<hr_clock::duration>(std::chrono::duration<double>(m_secondsBetweenFrames));
    m_lastFrameShowTime = (m_audioWithVideoActive || duration_to_double(now - due) > m_secondsBetweenFrames) ? now : due;

    m_frameShown = nextFrame;
    setExpectedFrame(m_frameShown);
    m_ui.frameNumberSpinBox->setValue(m_frameExpected);
    m_ui.frameNumberSlider->setFrame(m_frameExpected, false);
    m_framesCache[m_outputIndex].erase(it);
    nextFrame = (m_frameShown + 1) % vi->numFrames;
    referenceFrame.number = nextFrame;
    // the picture loops: the audio starts over with it, also after it ran out
    if (nextFrame == 0 && m_audioWithVideo) startAudioWithVideo(0);
  }

  nextFrame = (m_lastFrameRequestedForPlay + 1) % vi->numFrames;

  while (int(m_framesInQueue[m_outputIndex] + m_framesInProcess[m_outputIndex]) < playRequestsInFlightLimit()
         && (m_framesCache[m_outputIndex].size() <= m_cachedFramesLimit))
  {
    m_pVapourSynthScriptProcessor->requestFrameAsync(nextFrame, m_outputIndex, true);
    m_lastFrameRequestedForPlay = nextFrame;
    nextFrame = (nextFrame + 1) % vi->numFrames;
  }

  m_processingPlayQueue = false;
}

// The fuller the cache, the fewer requests in flight: a full cache needs a trickle that leaves the CPU to the picture (a burst of
// one 4K request per thread delayed it by 150 ms), an emptying one needs throughput, so the limit rises linearly to the full
// thread count at an empty cache and a heavy script settles where production meets consumption.
int PreviewDialog::playRequestsInFlightLimit() const
{
  const auto it = m_framesCache.find(m_outputIndex);
  const size_t cached = it == m_framesCache.end() ? 0 : it->second.size();
  const int threads = int(m_maxThreads);
  const int trickle = std::min(threads, 4);
  if (m_cachedFramesLimit == 0 || cached >= m_cachedFramesLimit) return trickle;
  const double fill = double(cached) / double(m_cachedFramesLimit);
  return std::max(trickle, int(std::lround(threads * (1.0 - fill))));
}

// END OF void PreviewDialog::slotProcessPlayQueue()
//==============================================================================

void PreviewDialog::slotProcessAudioPlayQueue()
{
  if (!m_playing) return;

  if (m_processingPlayQueue) return;
  m_processingPlayQueue = true;

  int numFrames = m_nodeInfo[m_outputIndex].numFrames();
  int nextFrame = (m_frameShown + 1) % numFrames;

  static double delay_estimate = 0.0;
  dropStaleFramesForPlay(nextFrame, numFrames);

  while (!m_framesCache[m_outputIndex].empty()) {
    auto ait = m_audioCache.find(nextFrame);
    if (ait == m_audioCache.end()) break;
    auto af = m_audioCache[nextFrame];

    double ms_offset = 0.0;
    hr_time_point now = hr_clock::now();
    double passed = duration_to_double(now - m_lastFrameShowTime);
    double secondsToNextFrame = m_secondsBetweenFrames - passed - delay_estimate;
    if (secondsToNextFrame > 0) {
      int millisecondsToNextFrame = std::round(secondsToNextFrame * 1000);
      ms_offset = secondsToNextFrame - millisecondsToNextFrame / 1000.0;
      m_pAudioPlayTimer->start(millisecondsToNextFrame);
      break;
    }

    m_lastFrameShowTime = hr_clock::now();
    m_pAudioIODevice->write(af.data);
    auto time_post = hr_clock::now();
    delay_estimate = duration_to_double(time_post - m_lastFrameShowTime) - ms_offset;
    m_audioCache.erase(nextFrame);

    Frame referenceFrame(nextFrame, m_outputIndex, nullptr);
    std::list<Frame>::const_iterator it
      = std::find(m_framesCache[m_outputIndex].begin(), m_framesCache[m_outputIndex].end(), referenceFrame);

    // caches are synced so this won't happen...
    if (it == m_framesCache[m_outputIndex].end()) break;

    setCurrentFrame(it->cpOutputFrame, it->cpPreviewFrame);
    m_frameShown = nextFrame;
    setExpectedFrame(m_frameShown);
    m_ui.frameNumberSpinBox->setValue(m_frameExpected);
    m_ui.frameNumberSlider->setFrame(m_frameExpected, false);
    m_framesCache[m_outputIndex].erase(it);
    nextFrame = (m_frameShown + 1) % numFrames;
    referenceFrame.number = nextFrame;
  }

  nextFrame = (m_lastFrameRequestedForPlay + 1) % numFrames;

  while (int(m_framesInQueue[m_outputIndex] + m_framesInProcess[m_outputIndex]) < playRequestsInFlightLimit()
         && (m_framesCache[m_outputIndex].size() <= m_cachedFramesLimit))
  {
    m_pVapourSynthScriptProcessor->requestFrameAsync(nextFrame, m_outputIndex, true);
    m_lastFrameRequestedForPlay = nextFrame;
    nextFrame = (nextFrame + 1) % numFrames;
  }

  if (m_framesCache[m_outputIndex].empty()) m_audioCache.clear();

  m_processingPlayQueue = false;
}

void PreviewDialog::slotLoadChapters()
{
  if (m_playing) return;

  if (m_fpsDen == 0) {
    QString infoString = tr("Warning: Load chapters requires clip having constant frame rate. Skipped");
    emit signalWriteLogMessage(mtWarning, infoString);
    return;
  }

  const QString lastUsedPath = m_pSettingsManager->getLastUsedPath();
  const QString filePath
    = QFileDialog::getOpenFileName(this, tr("Load chapters"), lastUsedPath, tr("Chapters file (*.txt;*.xml);;All files (*)"));
  QFile chaptersFile(filePath);
  if (!chaptersFile.open(QIODevice::ReadOnly | QIODevice::Text)) return;

#if (QT_VERSION < QT_VERSION_CHECK(6, 0, 0))
  static const QRegExp regExp(R"((\d{2}):(\d{2}):(\d{2})[\.:](\d{3})?)");
  while (!chaptersFile.atEnd()) {
    const QByteArray line = chaptersFile.readLine();
    if (regExp.indexIn(line) < 0) continue;

    const QStringList timecodes = regExp.capturedTexts();

    const double timecode = timecodes.at(1).toDouble() * 3600.0
                            + timecodes.at(2).toDouble() * 60.0
                            + timecodes.at(3).toDouble()
                            + timecodes.at(4).toDouble() / 1000;
    const int frameIndex = round(timecode * m_fpsNum / m_fpsDen);
    m_ui.frameNumberSlider->addBookmark(frameIndex);
  }
#else
  QRegularExpression regExp(R"((\d{2}):(\d{2}):(\d{2})[\.:](\d{3})?)");
  while (!chaptersFile.atEnd()) {
    const QByteArray line = chaptersFile.readLine();
    QRegularExpressionMatch match = regExp.match(line);
    if (!match.hasMatch()) continue;
    const QStringList timecodes = match.capturedTexts();

    const double timecode = timecodes.at(1).toDouble() * 3600.0
                            + timecodes.at(2).toDouble() * 60.0
                            + timecodes.at(3).toDouble()
                            + timecodes.at(4).toDouble() / 1000;
    const int frameIndex = round(timecode * m_fpsNum / m_fpsDen);
    m_ui.frameNumberSlider->addBookmark(frameIndex);
  }

#endif

  saveTimelineBookmarks();
}

// END OF void PreviewDialog::slotLoadBookmarks()
//==============================================================================

void PreviewDialog::slotClearBookmarks()
{
  if (m_playing) return;

  QMessageBox quesBox(this);
  vsedit::disableFontKerning(&quesBox);
  quesBox.setWindowTitle(tr("Clear Bookmarks"));
  quesBox.setText(tr("Do you really want to clear timeline bookmarks?"));
  quesBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
  quesBox.setDefaultButton(QMessageBox::No);
  int result = quesBox.exec();
  if (result == QMessageBox::No) return;

  m_ui.frameNumberSlider->clearBookmarks();
  saveTimelineBookmarks();
}

// END OF void PreviewDialog::slotClearBookmarks()
//==============================================================================

void PreviewDialog::slotBookmarkCurrentFrame()
{
  if (m_playing) return;

  m_ui.frameNumberSlider->slotBookmarkCurrentFrame();
  saveTimelineBookmarks();
}

// END OF void PreviewDialog::slotBookmarkCurrentFrame()
//==============================================================================

void PreviewDialog::slotUnbookmarkCurrentFrame()
{
  if (m_playing) return;

  m_ui.frameNumberSlider->slotUnbookmarkCurrentFrame();
  saveTimelineBookmarks();
}

// END OF void PreviewDialog::slotUnbookmarkCurrentFrame()
//==============================================================================

void PreviewDialog::slotGoToPreviousBookmark()
{
  if (m_playing) return;

  m_ui.frameNumberSlider->slotGoToPreviousBookmark();
}

// END OF void PreviewDialog::slotGoToPreviousBookmark()
//==============================================================================

void PreviewDialog::slotGoToNextBookmark()
{
  if (m_playing) return;

  m_ui.frameNumberSlider->slotGoToNextBookmark();
}

// END OF void PreviewDialog::slotGoToNextBookmark()
//==============================================================================

void PreviewDialog::slotPasteShownFrameNumberIntoScript() { emit signalPasteIntoScriptAtCursor(QString::number(m_frameShown)); }

// END OF void PreviewDialog::slotPasteShownFrameNumberIntoScript()
//==============================================================================

void PreviewDialog::slotSaveGeometry()
{
  m_pGeometrySaveTimer->stop();
  m_pSettingsManager->setPreviewDialogGeometry(m_windowGeometry);
}

void PreviewDialog::slotJumpToFrame()
{
  if (m_playing) return;

  if (busy()) return;

  int currFrameNumber = m_frameExpected;
  int lastFrameNumber = m_nodeInfo[m_outputIndex].numFrames() - 1;
  int frame = QInputDialog::getInt(this, "Jump to...", "Jump to frame...", currFrameNumber);
  if (frame < 0)  // Allowing -1, for example
    frame = lastFrameNumber + frame + 1;
  if (frame < 0) frame = 0;
  if (frame > lastFrameNumber) frame = lastFrameNumber;
  if (frame != currFrameNumber) { slotShowFrame(frame, true); }
}

QPoint PreviewDialog::loadLastScrollBarPositions() const { return m_pSettingsManager->getLastPreviewScrollBarPositions(); }

void PreviewDialog::saveLastScrollBarPositions()
{
  QPoint pos = m_ui.previewArea->getScrollBarPositions();
  m_pSettingsManager->setLastPreviewScrollBarPositions(pos);
}

// END OF void PreviewDialog::slotSaveGeometry()
//==============================================================================

namespace {

// VapourSynth channel bit -> Qt channel position. Both count in the WAVE order, Qt from 1: bit n is position n + 1,
// the second LFE has its own; the stereo, wide and surround direct pairs have no Qt position.
QAudioFormat::AudioChannelPosition qtChannelPosition(int a_vsBit)
{
  if (a_vsBit >= acFrontLeft && a_vsBit <= acTopBackRight) return QAudioFormat::AudioChannelPosition(a_vsBit + 1);
  if (a_vsBit == acLowFrequency2) return QAudioFormat::LFE2;
  return QAudioFormat::UnknownPosition;
}

// the sink's channel configuration for a VapourSynth layout; unknown when Qt has no position for one of its channels
QAudioFormat::ChannelConfig qtChannelConfig(uint64_t a_layout)
{
  quint32 config = 0;
  for (int bit = 0; bit < 64; ++bit) {
    if (!(a_layout & (uint64_t(1) << bit))) continue;
    const QAudioFormat::AudioChannelPosition position = qtChannelPosition(bit);
    if (position == QAudioFormat::UnknownPosition) return QAudioFormat::ChannelConfigUnknown;
    config |= 1u << position;
  }
  return QAudioFormat::ChannelConfig(config);
}

// weights of one channel in the stereo fold-down: the front pair as it is, centre to both sides, back, side and
// front-of-centre channels to their side at -3 dB, LFE left out, anything else at -3 dB to both sides
void foldDownWeights(int a_vsBit, float *a_pLeft, float *a_pRight)
{
  constexpr float m3dB = 0.70710678f;
  switch (a_vsBit) {
  case acFrontLeft: *a_pLeft = 1.0f; *a_pRight = 0.0f; break;
  case acFrontRight: *a_pLeft = 0.0f; *a_pRight = 1.0f; break;
  case acFrontCenter: *a_pLeft = m3dB; *a_pRight = m3dB; break;
  case acLowFrequency:
  case acLowFrequency2: *a_pLeft = 0.0f; *a_pRight = 0.0f; break;
  case acBackLeft:
  case acSideLeft:
  case acFrontLeftOFCenter: *a_pLeft = m3dB; *a_pRight = 0.0f; break;
  case acBackRight:
  case acSideRight:
  case acFrontRightOFCenter: *a_pLeft = 0.0f; *a_pRight = m3dB; break;
  default: *a_pLeft = m3dB; *a_pRight = m3dB; break;
  }
}

// sink channel of each source channel in the device's own layout: every channel goes to its position there; the
// back and the side pair stand in for each other when the device has only one of them. Empty when a channel finds
// no place (or has no Qt position).
std::vector<int> deviceChannelMap(uint64_t a_layout, QAudioFormat::ChannelConfig a_device)
{
  // the device's positions in ascending order are its channel order (WAVE order); bit 0 is "unknown"
  std::vector<int> devicePositions;
  for (int position = 1; position < 32; ++position)
    if (quint32(a_device) & (1u << position)) devicePositions.push_back(position);
  std::vector<int> sourcePositions;
  for (int bit = 0; bit < 64; ++bit) {
    if (!(a_layout & (uint64_t(1) << bit))) continue;
    const QAudioFormat::AudioChannelPosition position = qtChannelPosition(bit);
    if (position == QAudioFormat::UnknownPosition) return {};
    sourcePositions.push_back(position);
  }
  auto deviceIndex = [&devicePositions](int a_position) {
    const auto it = std::find(devicePositions.begin(), devicePositions.end(), a_position);
    return it == devicePositions.end() ? -1 : int(it - devicePositions.begin());
  };
  auto standIn = [](int a_position) {
    switch (a_position) {
    case QAudioFormat::BackLeft: return int(QAudioFormat::SideLeft);
    case QAudioFormat::SideLeft: return int(QAudioFormat::BackLeft);
    case QAudioFormat::BackRight: return int(QAudioFormat::SideRight);
    case QAudioFormat::SideRight: return int(QAudioFormat::BackRight);
    default: return int(QAudioFormat::UnknownPosition);
    }
  };

  std::vector<int> map;
  std::vector<bool> taken(devicePositions.size(), false);
  for (int position : sourcePositions) {
    const int index = deviceIndex(position);
    map.push_back(index);
    if (index >= 0) taken[index] = true;
  }
  for (size_t channel = 0; channel < map.size(); ++channel) {
    if (map[channel] >= 0) continue;
    const int other = standIn(sourcePositions[channel]);
    const int index = other == QAudioFormat::UnknownPosition ? -1 : deviceIndex(other);
    const bool usedBySource = std::find(sourcePositions.begin(), sourcePositions.end(), other) != sourcePositions.end();
    if (index < 0 || taken[index] || usedBySource) return {};
    map[channel] = index;
    taken[index] = true;
  }
  return map;
}

}  // namespace

void PreviewDialog::setAudioOutput()
{
  openAudioSink(m_nodeInfo[m_outputIndex].getAsAudio(), m_outputIndex);
}

bool PreviewDialog::openAudioSink(const VSAudioInfo *a_pAudioInfo, int a_outputIndex)
{
  stopAudioOutput();
  if (!a_pAudioInfo) return false;
  const int sourceChannels = a_pAudioInfo->format.numChannels;
  if (sourceChannels < 1) return false;

  // always 16 bit to the sink
  const int bytesPerSample = 2;
  auto sinkFormat = [a_pAudioInfo](int a_channels, QAudioFormat::ChannelConfig a_config) {
    QAudioFormat af;
    if (a_config != QAudioFormat::ChannelConfigUnknown)
      af.setChannelConfig(a_config);  // sets the channel count too
    else
      af.setChannelCount(a_channels);
    af.setSampleRate(a_pAudioInfo->sampleRate);
    af.setSampleFormat(QAudioFormat::Int16);
    return af;
  };

  QAudioDevice device = QMediaDevices::defaultAudioOutput();
  QAudioFormat af;
  int channels = 0;
  std::vector<int> channelMap;
  // all channels: with their positions from the layout, if the device takes them
  if (sourceChannels > 2 && m_playAllAudioChannels) {
#ifdef Q_OS_WIN
    // Qt (6.10, dev alike) writes the ChannelConfig bits as the WAVE channel mask without translating them, one bit
    // off (front left plays on front right, measured on a 7.1 device). So the sink takes the device's own channel
    // count without a config (Qt writes KSAUDIO_SPEAKER_DIRECTOUT and keeps the order), and readAudioFrame() puts
    // every channel at its position in the device's layout, which Qt reads correctly.
    const QAudioFormat::ChannelConfig deviceConfig = device.channelConfiguration();
    const std::vector<int> map = deviceChannelMap(a_pAudioInfo->format.channelLayout, deviceConfig);
    const int deviceChannels = int(qPopulationCount(quint32(deviceConfig) & ~1u));
    if (!map.empty() && deviceChannels > 2) {
      af = sinkFormat(deviceChannels, QAudioFormat::ChannelConfigUnknown);
      if (device.isFormatSupported(af)) {
        channels = deviceChannels;
        channelMap = map;
      }
    }
#else
    const QAudioFormat::ChannelConfig config = qtChannelConfig(a_pAudioInfo->format.channelLayout);
    if (config != QAudioFormat::ChannelConfigUnknown) {
      af = sinkFormat(sourceChannels, config);
      if (device.isFormatSupported(af)) channels = sourceChannels;
    }
#endif
    if (channels == 0)
      emit signalWriteLogMessage(mtWarning, tr("Audio output #%1: the audio device does not take its %2 channels; "
                                               "playing them folded down to stereo.").arg(a_outputIndex).arg(sourceChannels));
  }
  // otherwise as it is up to two channels, folded down to stereo above that (readAudioFrame())
  if (channels == 0) {
    channels = std::min(sourceChannels, 2);
    af = sinkFormat(channels, QAudioFormat::ChannelConfigUnknown);
    if (!device.isFormatSupported(af)) {
      qWarning() << QString("Audio format of node #%1 is not yet supported for playback.").arg(a_outputIndex).toStdString().c_str();
      return false;
    }
  }

  m_sinkChannels = channels;
  m_sinkChannelMap = channelMap;
  m_pAudioSink = new QAudioSink(device, af);
  m_pAudioSink->setVolume(m_audioVolume);
  m_pAudioSink->setBufferSize(channels * bytesPerSample * VS_AUDIO_FRAME_SAMPLES * 3);
  m_pAudioIODevice = m_pAudioSink->start();
  return m_pAudioIODevice != nullptr;
}

void PreviewDialog::stopAudioOutput()
{
  if (m_pAudioSink) {
    if (m_pAudioIODevice) m_pAudioIODevice->close();
    // reset() discards the queued audio; stop() drains it, so it would overlap the next start
    m_pAudioSink->reset();
    delete m_pAudioSink;
    m_pAudioSink = nullptr;
    m_pAudioIODevice = nullptr;
  }
  m_sinkChannels = 0;
  m_sinkChannelMap.clear();
  m_audioCache.clear();
}

void PreviewDialog::playAudioFrame()
{
  QByteArray frameData = readAudioFrame(m_cpFrame, m_nodeInfo[m_outputIndex].getAsAudio());
  if (frameData.size() > 0 && m_pAudioSink) { m_pAudioIODevice->write(frameData); }
}

// interleaved 16 bit samples for the sink, in an array of its own: the frame is released after the caller returns
QByteArray PreviewDialog::readAudioFrame(const VSFrame *a_cpFrame, const VSAudioInfo *a_pAudioInfo) const
{
  if (!a_cpFrame || !a_pAudioInfo) return QByteArray();
  if (m_cpVSAPI->getFrameType(a_cpFrame) != mtAudio) return QByteArray();

  const int numChannels = a_pAudioInfo->format.numChannels;
  if (numChannels < 1) return QByteArray();
  // what the open sink takes; without one, what it would take in stereo mode
  const int outChannels = m_sinkChannels > 0 ? m_sinkChannels : std::min(numChannels, 2);
  const bool mapped = (m_sinkChannels > 0 && int(m_sinkChannelMap.size()) == numChannels);
  const bool foldDown = (!mapped && outChannels == 2 && numChannels > 2);
  if (outChannels != numChannels && !foldDown && !mapped) return QByteArray();
  const int bytesPerSample = a_pAudioInfo->format.bytesPerSample;
  const int bitsPerSample = a_pAudioInfo->format.bitsPerSample;
  const bool isFloat = a_pAudioInfo->format.sampleType == stFloat;
  const int samples = m_cpVSAPI->getFrameLength(a_cpFrame);

  auto sampleAt = [&](const uint8_t *a_in, int a_i) -> int16_t {
    if (isFloat) return dither32Fto16(reinterpret_cast<const float *>(a_in)[a_i]);
    if (bytesPerSample == 2) return reinterpret_cast<const int16_t *>(a_in)[a_i];
    if (bitsPerSample == 32) return int16_t(dither32to16(reinterpret_cast<const uint32_t *>(a_in)[a_i]));
    return int16_t(reinterpret_cast<const int32_t *>(a_in)[a_i] >> (bitsPerSample - 16));
  };

  QByteArray data(samples * outChannels * 2, Qt::Uninitialized);
  int16_t *out = reinterpret_cast<int16_t *>(data.data());
  // the device's own layout: every channel at its place there, the device's other channels silent
  if (mapped) {
    data.fill(0);
    for (int channel = 0; channel < numChannels; ++channel) {
      const uint8_t *in = m_cpVSAPI->getReadPtr(a_cpFrame, channel);
      const int target = m_sinkChannelMap[channel];
      for (int i = 0; i < samples; ++i) out[i * outChannels + target] = sampleAt(in, i);
    }
    return data;
  }
  if (!foldDown) {
    for (int channel = 0; channel < numChannels; ++channel) {
      const uint8_t *in = m_cpVSAPI->getReadPtr(a_cpFrame, channel);
      for (int i = 0; i < samples; ++i) out[i * numChannels + channel] = sampleAt(in, i);
    }
    return data;
  }

  // stereo fold-down: the frame's planes come in the order of the layout's bits; the mix is halved against clipping
  std::vector<int> bits;
  for (int bit = 0; bit < 64; ++bit)
    if (a_pAudioInfo->format.channelLayout & (uint64_t(1) << bit)) bits.push_back(bit);
  std::vector<float> left(samples, 0.0f);
  std::vector<float> right(samples, 0.0f);
  for (int channel = 0; channel < numChannels; ++channel) {
    float weightLeft = 0.0f;
    float weightRight = 0.0f;
    foldDownWeights(channel < int(bits.size()) ? bits[channel] : -1, &weightLeft, &weightRight);
    weightLeft *= 0.5f;
    weightRight *= 0.5f;
    if (weightLeft == 0.0f && weightRight == 0.0f) continue;
    const uint8_t *in = m_cpVSAPI->getReadPtr(a_cpFrame, channel);
    for (int i = 0; i < samples; ++i) {
      const float value = sampleAt(in, i);
      left[i] += weightLeft * value;
      right[i] += weightRight * value;
    }
  }
  for (int i = 0; i < samples; ++i) {
    out[i * 2] = int16_t(std::clamp(std::lround(left[i]), -32768L, 32767L));
    out[i * 2 + 1] = int16_t(std::clamp(std::lround(right[i]), -32768L, 32767L));
  }
  return data;
}

void PreviewDialog::findAudioWithVideo()
{
  m_audioWithVideoIndex = -1;
  if (!m_currentIsAudio) {
    for (int index : m_outputIndices) {
      if (index == m_outputIndex) continue;
      VSNodeInfo info = m_pVapourSynthScriptProcessor->nodeInfo(index);
      const VSAudioInfo *audioInfo = info.isAudio() ? info.getAsAudio() : nullptr;
      // any channel count: more than two play folded down to stereo, or all of them (see openAudioSink())
      if (!audioInfo) continue;
      m_audioWithVideoIndex = index;
      m_audioWithVideoFormat = *audioInfo;
      break;
    }
  }
  m_ui.audioButton->setEnabled(m_audioWithVideoIndex >= 0);
}

void PreviewDialog::slotToggleAudioWithVideo(bool a_on)
{
  m_audioWithVideo = a_on;
  if (!m_playing || m_currentIsAudio) return;
  if (!a_on) {
    stopAudioWithVideo();
    m_lastFrameShowTime = hr_clock::now();
    return;
  }
  const int numFrames = m_nodeInfo[m_outputIndex].numFrames();
  if (numFrames > 0) startAudioWithVideo((m_frameShown + 1) % numFrames);
}

void PreviewDialog::slotAudioChannelsChanged()
{
  m_playAllAudioChannels = m_ui.audioChannelsComboBox->currentData().toBool();
  m_pSettingsManager->setPlayAllAudioChannels(m_playAllAudioChannels);

  // an open sink has the old channel count: opened again, from where playback is
  if (m_currentIsAudio) {
    const bool playing = m_playing;
    if (playing) slotPlay(false);
    setAudioOutput();
    if (playing) slotPlay(true);
  }
  else if (m_audioWithVideoActive) {
    stopAudioWithVideo();
    m_lastFrameShowTime = hr_clock::now();
    const int numFrames = m_nodeInfo[m_outputIndex].numFrames();
    if (numFrames > 0) startAudioWithVideo((m_frameShown + 1) % numFrames);
  }
}

// the audio clock starts at a_firstFrame: from the sample under that frame, the first audio frame cut to it
bool PreviewDialog::startAudioWithVideo(int a_firstFrame)
{
  stopAudioWithVideo();
  if (m_audioWithVideoIndex < 0 || m_fpsNum <= 0 || m_fpsDen <= 0) return false;
  const int64_t firstSample = int64_t(a_firstFrame) * m_audioWithVideoFormat.sampleRate * m_fpsDen / m_fpsNum;
  if (firstSample >= m_audioWithVideoFormat.numSamples) return false;
  if (!openAudioSink(&m_audioWithVideoFormat, m_audioWithVideoIndex)) {
    stopAudioOutput();
    return false;
  }
  m_audioWithVideoStartFrame = a_firstFrame;
  m_audioWithVideoNextRequest = int(firstSample / VS_AUDIO_FRAME_SAMPLES);
  m_audioWithVideoNextWrite = m_audioWithVideoNextRequest;
  m_audioWithVideoSkipBytes = int(firstSample % VS_AUDIO_FRAME_SAMPLES) * m_sinkChannels * 2;
  m_audioWithVideoInFlight = 0;
  m_audioWithVideoActive = true;
  m_pAudioWithVideoTimer->start();
  slotFeedAudioWithVideo();
  return true;
}

void PreviewDialog::stopAudioWithVideo()
{
  if (!m_audioWithVideoActive) return;
  m_audioWithVideoActive = false;
  m_pAudioWithVideoTimer->stop();
  stopAudioOutput();
  m_audioWithVideoCache.clear();
  m_audioWithVideoPending.clear();
}

// seconds played since startAudioWithVideo()
double PreviewDialog::audioWithVideoClock() const
{
  if (!m_pAudioSink) return 0.0;
#ifdef Q_OS_WIN
  // the Windows backend's processedUSecs() already leaves out the sink buffer
  return std::max(0.0, m_pAudioSink->processedUSecs() / 1e6);
#else
  // what the sink took, minus what still waits in its buffer (not measured on these backends)
  const double bytesPerSecond = double(m_audioWithVideoFormat.sampleRate) * m_sinkChannels * 2;
  const double buffered = double(m_pAudioSink->bufferSize() - m_pAudioSink->bytesFree()) / bytesPerSecond;
  return std::max(0.0, m_pAudioSink->processedUSecs() / 1e6 - buffered);
#endif
}

void PreviewDialog::slotFeedAudioWithVideo()
{
  if (!m_audioWithVideoActive || !m_pAudioSink || !m_pAudioIODevice) return;

  // in order, as much as the sink takes
  while (true) {
    if (m_audioWithVideoPending.isEmpty()) {
      auto it = m_audioWithVideoCache.find(m_audioWithVideoNextWrite);
      if (it == m_audioWithVideoCache.end()) break;
      m_audioWithVideoPending = it->second;
      m_audioWithVideoCache.erase(it);
      ++m_audioWithVideoNextWrite;
      if (m_audioWithVideoSkipBytes > 0) {
        m_audioWithVideoPending.remove(0, m_audioWithVideoSkipBytes);
        m_audioWithVideoSkipBytes = 0;
      }
      if (m_audioWithVideoPending.isEmpty()) continue;
    }
    const qint64 room = m_pAudioSink->bytesFree();
    if (room <= 0) break;
    const qint64 written = m_pAudioIODevice->write(m_audioWithVideoPending.constData(), std::min<qint64>(room, m_audioWithVideoPending.size()));
    if (written <= 0) break;
    m_audioWithVideoPending.remove(0, written);
    if (!m_audioWithVideoPending.isEmpty()) break;
  }

  // about a second requested ahead
  const int ahead = 16;
  while ((m_audioWithVideoInFlight + int(m_audioWithVideoCache.size())) < ahead
         && m_audioWithVideoNextRequest < m_audioWithVideoFormat.numFrames) {
    m_pVapourSynthScriptProcessor->requestFrameAsync(m_audioWithVideoNextRequest, m_audioWithVideoIndex, false);
    ++m_audioWithVideoNextRequest;
    ++m_audioWithVideoInFlight;
  }

  // the audio ran out before the picture: the picture goes on with its own timing
  if (m_audioWithVideoNextWrite >= m_audioWithVideoFormat.numFrames && m_audioWithVideoPending.isEmpty()
      && m_pAudioSink->bytesFree() >= m_pAudioSink->bufferSize()) {
    stopAudioWithVideo();
    m_lastFrameShowTime = hr_clock::now();
  }

  if (m_playing) slotProcessPlayQueue();
}

// frames requested before a jump would fill the cache and block new requests
void PreviewDialog::dropStaleFramesForPlay(int a_nextFrame, int a_numFrames)
{
  const int window = int(m_cachedFramesLimit + 4 * m_maxThreads) + 16;
  std::list<Frame> &cache = m_framesCache[m_outputIndex];
  for (auto it = cache.begin(); it != cache.end();) {
    const int ahead = ((it->number - a_nextFrame) % a_numFrames + a_numFrames) % a_numFrames;
    if (ahead <= window) {
      ++it;
      continue;
    }
    m_cpVSAPI->freeFrame(it->cpOutputFrame);
    m_cpVSAPI->freeFrame(it->cpPreviewFrame);
    it = cache.erase(it);
  }
  for (auto it = m_audioCache.begin(); it != m_audioCache.end();) {
    const int ahead = ((it->first - a_nextFrame) % a_numFrames + a_numFrames) % a_numFrames;
    it = ahead <= window ? std::next(it) : m_audioCache.erase(it);
  }
}

void PreviewDialog::slotToggleFrameProps()
{
  if (m_pFramePropsPanel->isVisible()) { m_pFramePropsPanel->setVisible(false); }
  else {
    updateFrameProps(true);
    m_pFramePropsPanel->setVisible(true);
  }
}
// END OF void PreviewDialog::slotToggleFrameProps()
//==============================================================================

void PreviewDialog::slotSwitchOutputIndex(int a_outputIndex)
{
  // Assuming there's a change
  if (a_outputIndex == m_outputIndex) return;

  // Assuming already initialized
  if (!m_pVapourSynthScriptProcessor->isInitialized()) return;

  // Don't switch when playing (avoiding big troubles ahead)
  if (m_playing) return;

  // Don't switch when busy processing the current frame
  if (busy()) return;

  // Check if output index is available
  VSNodeInfo ni = m_pVapourSynthScriptProcessor->nodeInfo(a_outputIndex);
  if (ni.isInvalid()) return;
  stopAudioOutput();
  m_currentIsAudio = ni.mediaType() == mtAudio;
  m_outputIndex = a_outputIndex;

  // Update stuff
  m_clipName = "";
  m_sceneName = "";
  m_toChangeTitle = true;

  m_nodeInfo[m_outputIndex] = ni;
  m_pVapourSynthScriptProcessor->setPreviewSize(previewSizeForDisplay());
  int lastFrameNumber = m_nodeInfo[m_outputIndex].numFrames() - 1;
  m_ui.frameNumberSpinBox->setMaximum(lastFrameNumber);
  m_ui.frameNumberSlider->setFramesNumber(m_nodeInfo[m_outputIndex].numFrames(), false);
  auto fpsPair = m_nodeInfo[m_outputIndex].fpsPair();
  m_fpsNum = fpsPair.first;
  m_fpsDen = fpsPair.second;
  m_ui.frameNumberSlider->setFPS(m_fpsDen == 0 ? 0.0 : (double)m_fpsNum / (double)m_fpsDen);

  m_pStatusBarWidget->setNodeInfo(m_nodeInfo[m_outputIndex], m_cpVSAPI);

  bool setFrameFromTimestamps = false;
  SyncOutputNodesMode syncMode = m_pSettingsManager->getSyncOutputMode();
  if (syncMode == SyncOutputNodesMode::Time)
    setFrameFromTimestamps = true;
  else if (syncMode == SyncOutputNodesMode::FromTimeLine) {
    TimeLineSlider::DisplayMode timeLineMode = (TimeLineSlider::DisplayMode)m_ui.timeLineModeComboBox->currentData().toInt();
    if (timeLineMode == TimeLineSlider::DisplayMode::Time) setFrameFromTimestamps = true;
  }
  if (setFrameFromTimestamps) m_frameExpected = timestampToFrame(m_frameTimestampExpected);

  if (m_frameExpected > lastFrameNumber)
    setExpectedFrame(lastFrameNumber);
  else if (m_frameExpected < 0)
    setExpectedFrame(0);

  if (m_currentIsAudio) {
    if (m_ui.cropCheckButton->isChecked()) m_ui.cropCheckButton->click();
    m_ui.cropCheckButton->setEnabled(false);
    m_pActionToggleCropPanel->setEnabled(false);
    m_ui.saveSnapshotButton->setEnabled(false);
    m_pActionSaveSnapshot->setEnabled(false);
    m_pStatusBarWidget->setColorPickerString("");
    m_ui.playFpsLimitSpinBox->setEnabled(false);
    m_ui.playFpsLimitModeComboBox->setEnabled(false);
    int comboIndex = m_ui.playFpsLimitModeComboBox->findData((int)PlayFPSLimitMode::FromVideo);
    if (comboIndex != -1) m_ui.playFpsLimitModeComboBox->setCurrentIndex(comboIndex);

    setAudioOutput();
  }
  else {
    resetCropSpinBoxes();
    m_ui.cropCheckButton->setEnabled(true);
    m_pActionToggleCropPanel->setEnabled(true);
    m_ui.saveSnapshotButton->setEnabled(true);
    m_pActionSaveSnapshot->setEnabled(true);
    m_ui.playFpsLimitSpinBox->setEnabled(true);
    m_ui.playFpsLimitModeComboBox->setEnabled(true);
  }
  slotSetPlayFPSLimit();

  resetCropSpinBoxes();
  findAudioWithVideo();

  m_pVapourSynthScriptProcessor->requestFrameAsync(m_frameExpected, m_outputIndex, true);

  slotShowFrame(m_frameExpected, false);
}

// END OF void PreviewDialog::slotSwitchOutputIndex(int a_outputIndex)
//==============================================================================

void PreviewDialog::slotEnableSwitchOutputIndex(bool a_idle)
{
  if (m_playing) {
    m_ui.outputIndexComboBox->setEnabled(false);
    return;
  }
  m_ui.outputIndexComboBox->setEnabled(a_idle);
}

void PreviewDialog::setOutputIndex(int a_index)
{
  if (!m_ui.outputIndexComboBox->isEnabled()) return;

  if (m_playing) return;

  if (a_index == m_outputIndex) return;

  if (m_outputIndices.size() == 0) return slotSwitchOutputIndex(a_index);

  if (vsedit::contains(m_outputIndices, a_index)) { m_ui.outputIndexComboBox->setCurrentText(QString::number(a_index)); }
  else {
    emit signalWriteLogMessage(mtWarning, QString("Couldn't resolve output node #%1.").arg(a_index));
  }
}

void PreviewDialog::slotSwitchToPreviousOutputIndex()
{
  size_t num = m_outputIndices.size();
  if (num <= 1) return;

  if (m_outputIndex == m_outputIndices[0]) return setOutputIndex(m_outputIndices[num - 1]);

  auto idx = std::upper_bound(m_outputIndices.begin(), m_outputIndices.end(), m_outputIndex - 1);
  if (idx == m_outputIndices.end())
    return setOutputIndex(m_outputIndices[num - 1]);
  else
    return setOutputIndex(*(idx - 1));
}

void PreviewDialog::slotSwitchToNextOutputIndex()
{
  size_t num = m_outputIndices.size();
  if (num <= 1) return;

  if (m_outputIndex == m_outputIndices[num - 1]) return setOutputIndex(m_outputIndices[0]);

  auto idx = std::lower_bound(m_outputIndices.begin(), m_outputIndices.end(), m_outputIndex + 1);
  if (idx == m_outputIndices.end())
    return setOutputIndex(m_outputIndices[0]);
  else
    return setOutputIndex(*idx);
}

void PreviewDialog::createActionsAndMenus()
{
  struct ActionToCreate {
      QAction **ppAction;
      const char *id;
      bool checkable;
      const char *slotToConnect;
  };

  ActionToCreate actionsToCreate[] = {
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionFrameToClipboard,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_FRAME_TO_CLIPBOARD, false, SLOT(slotFrameToClipboard())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSaveSnapshot,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_SAVE_SNAPSHOT, false,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               SLOT(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 slotSaveSnapshot())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionToggleZoomPanel,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_TOGGLE_ZOOM_PANEL, true, SLOT(slotToggleZoomPanelVisible(bool))},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSetZoomModeNoZoom, ACTION_ID_SET_ZOOM_MODE_NO_ZOOM, true, SLOT(slotZoomModeChanged())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSetZoomModeFixedRatio,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_SET_ZOOM_MODE_FIXED_RATIO, true, SLOT(slotZoomModeChanged())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSetZoomModeFitToFrame, ACTION_ID_SET_ZOOM_MODE_FIT_TO_FRAME, true,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               SLOT(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 slotZoomModeChanged())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSetZoomScaleModeNearest,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_SET_ZOOM_SCALE_MODE_NEAREST, true, SLOT(slotScaleModeChanged())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSetZoomScaleModeBilinear,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_SET_ZOOM_SCALE_MODE_BILINEAR, true, SLOT(slotScaleModeChanged())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionToggleCropPanel,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_TOGGLE_CROP_PANEL,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               true,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               SLOT(slotToggleCropPanelVisible(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 bool))},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionToggleTimeLinePanel,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_TOGGLE_TIMELINE_PANEL,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               true,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               SLOT(slotToggleTimeLinePanelVisible(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 bool))},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSetTimeLineModeTime,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_SET_TIMELINE_MODE_TIME,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               true, SLOT(slotTimeLineModeChanged())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSetTimeLineModeFrames,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_SET_TIMELINE_MODE_FRAMES,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               true,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               SLOT(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 slotTimeLineModeChanged())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionTimeStepForward,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_TIME_STEP_FORWARD, false, SLOT(slotTimeStepForward())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionTimeStepBack, ACTION_ID_TIME_STEP_BACK, false, SLOT(slotTimeStepBack())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionPasteCropSnippetIntoScript,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_PASTE_CROP_SNIPPET_INTO_SCRIPT, false, SLOT(slotPasteCropSnippetIntoScript())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionAdvancedSettingsDialog,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_ADVANCED_PREVIEW_SETTINGS, false, SLOT(slotCallAdvancedSettingsDialog())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionToggleColorPicker, ACTION_ID_TOGGLE_COLOR_PICKER, true, SLOT(slotToggleColorPicker(bool))},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionPlay, ACTION_ID_PLAY, true, SLOT(slotPlay(bool))},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionLoadChapters, ACTION_ID_TIMELINE_LOAD_CHAPTERS, false, SLOT(slotLoadChapters())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionClearBookmarks, ACTION_ID_TIMELINE_CLEAR_BOOKMARKS, false, SLOT(slotClearBookmarks())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionBookmarkCurrentFrame,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_TIMELINE_BOOKMARK_CURRENT_FRAME, false, SLOT(slotBookmarkCurrentFrame())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionUnbookmarkCurrentFrame,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_TIMELINE_UNBOOKMARK_CURRENT_FRAME, false, SLOT(slotUnbookmarkCurrentFrame())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionGoToPreviousBookmark,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_TIMELINE_GO_TO_PREVIOUS_BOOKMARK, false, SLOT(slotGoToPreviousBookmark())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionGoToNextBookmark,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_TIMELINE_GO_TO_NEXT_BOOKMARK, false, SLOT(slotGoToNextBookmark())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionPasteShownFrameNumberIntoScript,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_PASTE_SHOWN_FRAME_NUMBER_INTO_SCRIPT, false, SLOT(slotPasteShownFrameNumberIntoScript())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionJumpToFrame,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_JUMP_TO_FRAME, false, SLOT(slotJumpToFrame())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionToggleFramePropsPanel, ACTION_ID_TOGGLE_FRAME_PROPS, false, SLOT(slotToggleFrameProps())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToOutputIndex0,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_SET_OUTPUT_INDEX_0, false, SLOT(slotSwitchOutputIndex0())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToOutputIndex1, ACTION_ID_SET_OUTPUT_INDEX_1, false, SLOT(slotSwitchOutputIndex1())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToOutputIndex2,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_SET_OUTPUT_INDEX_2, false, SLOT(slotSwitchOutputIndex2())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToOutputIndex3, ACTION_ID_SET_OUTPUT_INDEX_3, false, SLOT(slotSwitchOutputIndex3())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToOutputIndex4,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_SET_OUTPUT_INDEX_4, false, SLOT(slotSwitchOutputIndex4())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToOutputIndex5, ACTION_ID_SET_OUTPUT_INDEX_5, false, SLOT(slotSwitchOutputIndex5())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToOutputIndex6,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_SET_OUTPUT_INDEX_6, false, SLOT(slotSwitchOutputIndex6())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToOutputIndex7, ACTION_ID_SET_OUTPUT_INDEX_7, false, SLOT(slotSwitchOutputIndex7())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToOutputIndex8,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_SET_OUTPUT_INDEX_8, false, SLOT(slotSwitchOutputIndex8())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToOutputIndex9, ACTION_ID_SET_OUTPUT_INDEX_9, false, SLOT(slotSwitchOutputIndex9())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToOutputIndex10,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_SET_OUTPUT_INDEX_10, false, SLOT(slotSwitchOutputIndex10())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToOutputIndex11, ACTION_ID_SET_OUTPUT_INDEX_11, false, SLOT(slotSwitchOutputIndex11())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToOutputIndex12,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_SET_OUTPUT_INDEX_12, false, SLOT(slotSwitchOutputIndex12())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToOutputIndex13, ACTION_ID_SET_OUTPUT_INDEX_13, false, SLOT(slotSwitchOutputIndex13())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToOutputIndex14,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_SET_OUTPUT_INDEX_14,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               false, SLOT(slotSwitchOutputIndex14())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToOutputIndex15,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_SET_OUTPUT_INDEX_15,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               false,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               SLOT(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 slotSwitchOutputIndex15())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToOutputIndex16,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_SET_OUTPUT_INDEX_16,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               false, SLOT(slotSwitchOutputIndex16())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToOutputIndex17,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_SET_OUTPUT_INDEX_17,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               false,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               SLOT(slotSwitchOutputIndex17())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToOutputIndex18,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_SET_OUTPUT_INDEX_18,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               false, SLOT(slotSwitchOutputIndex18())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToOutputIndex19,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_SET_OUTPUT_INDEX_19,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               false,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               SLOT(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 slotSwitchOutputIndex19())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToPreviousOutputIndex,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_PREVIOUS_OUTPUT_INDEX,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               false,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               SLOT(slotSwitchToPreviousOutputIndex())},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {&m_pActionSwitchToNextOutputIndex,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ACTION_ID_NEXT_OUTPUT_INDEX,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               false,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               SLOT(
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 slotSwitchToNextOutputIndex())},
  };

  for (ActionToCreate &item : actionsToCreate) {
    QAction *pAction = m_pSettingsManager->createStandardAction(item.id, this);
    *item.ppAction = pAction;
    pAction->setCheckable(item.checkable);
    m_settableActionsList.push_back(pAction);
  }

  //------------------------------------------------------------------------------

  m_pPreviewContextMenu = new QMenu(this);
  vsedit::disableFontKerning(m_pPreviewContextMenu);
  m_pPreviewContextMenu->addAction(m_pActionJumpToFrame);
  m_pPreviewContextMenu->addAction(m_pActionFrameToClipboard);
  m_pPreviewContextMenu->addAction(m_pActionSaveSnapshot);
  m_pPreviewContextMenu->addAction(m_pActionToggleFramePropsPanel);
  m_pActionToggleZoomPanel->setChecked(m_pSettingsManager->getZoomPanelVisible());
  m_pPreviewContextMenu->addAction(m_pActionToggleZoomPanel);

  //------------------------------------------------------------------------------

  m_pMenuZoomModes = new QMenu(m_pPreviewContextMenu);
  vsedit::disableFontKerning(m_pMenuZoomModes);
  m_pMenuZoomModes->setTitle(tr("Zoom mode"));
  m_pPreviewContextMenu->addMenu(m_pMenuZoomModes);

  m_pActionGroupZoomModes = new QActionGroup(this);

  ZoomMode zoomMode = m_pSettingsManager->getZoomMode();

  struct ZoomModeAction {
      QAction *pAction;
      ZoomMode zoomMode;
  };

  ZoomModeAction zoomModeActions[] = {
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {m_pActionSetZoomModeNoZoom,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ZoomMode::
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 NoZoom},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {m_pActionSetZoomModeFixedRatio, ZoomMode::FixedRatio},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {m_pActionSetZoomModeFitToFrame,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               ZoomMode::
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 FitToFrame},
  };

  for (ZoomModeAction &action : zoomModeActions) {
    QString id = action.pAction->data().toString();
    action.pAction->setActionGroup(m_pActionGroupZoomModes);
    m_pMenuZoomModes->addAction(action.pAction);
    m_actionIDToZoomModeMap[id] = action.zoomMode;
    addAction(action.pAction);
    if (zoomMode == action.zoomMode) action.pAction->setChecked(true);
  }

  //------------------------------------------------------------------------------

  m_pMenuZoomScaleModes = new QMenu(m_pPreviewContextMenu);
  vsedit::disableFontKerning(m_pMenuZoomScaleModes);
  m_pMenuZoomScaleModes->setTitle(tr("Zoom scale mode"));
  m_pPreviewContextMenu->addMenu(m_pMenuZoomScaleModes);

  m_pActionGroupZoomScaleModes = new QActionGroup(this);

  Qt::TransformationMode scaleMode = m_pSettingsManager->getScaleMode();

  struct ScaleModeAction {
      QAction *pAction;
      Qt::TransformationMode scaleMode;
  };

  ScaleModeAction scaleModeActions[] = {
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {m_pActionSetZoomScaleModeNearest,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               Qt::
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 FastTransformation},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {m_pActionSetZoomScaleModeBilinear,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               Qt::
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 SmoothTransformation},
  };

  for (ScaleModeAction &action : scaleModeActions) {
    QString id = action.pAction->data().toString();
    action.pAction->setActionGroup(m_pActionGroupZoomScaleModes);
    m_pMenuZoomScaleModes->addAction(action.pAction);
    m_actionIDToZoomScaleModeMap[id] = action.scaleMode;
    addAction(action.pAction);
    if (scaleMode == action.scaleMode) action.pAction->setChecked(true);
  }

  bool noZoom = (zoomMode == ZoomMode::NoZoom);
  m_pMenuZoomScaleModes->setEnabled(!noZoom);

  //------------------------------------------------------------------------------

  m_pPreviewContextMenu->addAction(m_pActionToggleCropPanel);
  m_pPreviewContextMenu->addAction(m_pActionToggleTimeLinePanel);
  m_pActionToggleTimeLinePanel->setChecked(m_pSettingsManager->getTimeLinePanelVisible());

  //------------------------------------------------------------------------------

  m_pMenuTimeLineModes = new QMenu(m_pPreviewContextMenu);
  vsedit::disableFontKerning(m_pMenuTimeLineModes);
  m_pMenuTimeLineModes->setTitle(tr("Timeline display mode"));
  m_pPreviewContextMenu->addMenu(m_pMenuTimeLineModes);

  m_pActionGroupTimeLineModes = new QActionGroup(this);

  TimeLineSlider::DisplayMode timeLineMode = m_pSettingsManager->getTimeLineMode();

  struct TimeLineModeAction {
      QAction *pAction;
      TimeLineSlider::DisplayMode timeLineMode;
  };

  TimeLineModeAction timeLineModeAction[] = {
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {m_pActionSetTimeLineModeTime,
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               TimeLineSlider::
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 DisplayMode::
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                   Time},
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                              {m_pActionSetTimeLineModeFrames, TimeLineSlider::
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 DisplayMode::
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                   Frames},
  };

  for (TimeLineModeAction &action : timeLineModeAction) {
    QString id = action.pAction->data().toString();
    action.pAction->setActionGroup(m_pActionGroupTimeLineModes);
    m_pMenuTimeLineModes->addAction(action.pAction);
    m_actionIDToTimeLineModeMap[id] = action.timeLineMode;
    addAction(action.pAction);
    if (timeLineMode == action.timeLineMode) action.pAction->setChecked(true);
  }

  //------------------------------------------------------------------------------

  addAction(m_pActionTimeStepForward);
  addAction(m_pActionTimeStepBack);

  m_pActionToggleColorPicker->setChecked(m_pSettingsManager->getColorPickerVisible());
  m_pPreviewContextMenu->addAction(m_pActionToggleColorPicker);

  m_pActionPlay->setChecked(false);
  addAction(m_pActionPlay);

  addAction(m_pActionLoadChapters);
  addAction(m_pActionClearBookmarks);
  addAction(m_pActionBookmarkCurrentFrame);
  addAction(m_pActionUnbookmarkCurrentFrame);
  addAction(m_pActionGoToPreviousBookmark);
  addAction(m_pActionGoToNextBookmark);

  addAction(m_pActionPasteShownFrameNumberIntoScript);
  m_pPreviewContextMenu->addAction(m_pActionPasteShownFrameNumberIntoScript);

  addAction(m_pActionJumpToFrame);
  addAction(m_pActionToggleFramePropsPanel);
  //------------------------------------------------------------------------------

  addAction(m_pActionSwitchToOutputIndex0);
  addAction(m_pActionSwitchToOutputIndex1);
  addAction(m_pActionSwitchToOutputIndex2);
  addAction(m_pActionSwitchToOutputIndex3);
  addAction(m_pActionSwitchToOutputIndex4);
  addAction(m_pActionSwitchToOutputIndex5);
  addAction(m_pActionSwitchToOutputIndex6);
  addAction(m_pActionSwitchToOutputIndex7);
  addAction(m_pActionSwitchToOutputIndex8);
  addAction(m_pActionSwitchToOutputIndex9);
  addAction(m_pActionSwitchToOutputIndex10);
  addAction(m_pActionSwitchToOutputIndex11);
  addAction(m_pActionSwitchToOutputIndex12);
  addAction(m_pActionSwitchToOutputIndex13);
  addAction(m_pActionSwitchToOutputIndex14);
  addAction(m_pActionSwitchToOutputIndex15);
  addAction(m_pActionSwitchToOutputIndex16);
  addAction(m_pActionSwitchToOutputIndex17);
  addAction(m_pActionSwitchToOutputIndex18);
  addAction(m_pActionSwitchToOutputIndex19);
  addAction(m_pActionSwitchToPreviousOutputIndex);
  addAction(m_pActionSwitchToNextOutputIndex);

  //------------------------------------------------------------------------------

  for (ActionToCreate &item : actionsToCreate) {
    const char *signal = item.checkable ? SIGNAL(toggled(bool)) : SIGNAL(triggered());
    connect(*item.ppAction, signal, this, item.slotToConnect);
  }
}

// END OF void PreviewDialog::createActionsAndMenus()
//==============================================================================

void PreviewDialog::setUpZoomPanel()
{
  m_ui.zoomPanel->setVisible(m_pSettingsManager->getZoomPanelVisible());

  m_ui.zoomRatioSpinBox->setLocale(QLocale("C"));

  m_ui.zoomCheckButton->setDefaultAction(m_pActionToggleZoomPanel);

  m_ui.zoomModeComboBox->addItem(QIcon(":zoom_no_zoom.png"), tr("No zoom"), (int)ZoomMode::NoZoom);
  m_ui.zoomModeComboBox->addItem(QIcon(":zoom_fixed_ratio.png"), tr("Fixed ratio"), (int)ZoomMode::FixedRatio);
  m_ui.zoomModeComboBox->addItem(QIcon(":zoom_fit_to_frame.png"), tr("Fit to frame"), (int)ZoomMode::FitToFrame);

  ZoomMode zoomMode = m_pSettingsManager->getZoomMode();
  int comboIndex = m_ui.zoomModeComboBox->findData((int)zoomMode);
  if (comboIndex != -1) m_ui.zoomModeComboBox->setCurrentIndex(comboIndex);
  bool fixedRatio(zoomMode == ZoomMode::FixedRatio);
  m_ui.zoomRatioSpinBox->setEnabled(fixedRatio);

  double zoomRatio = m_pSettingsManager->getZoomRatio();
  m_ui.zoomRatioSpinBox->setValue(zoomRatio);

  m_ui.scaleModeComboBox->addItem(tr("Nearest"), (int)Qt::FastTransformation);
  m_ui.scaleModeComboBox->addItem(tr("Bilinear"), (int)Qt::SmoothTransformation);
  bool noZoom = (zoomMode == ZoomMode::NoZoom);
  m_ui.scaleModeComboBox->setEnabled(!noZoom);

  Qt::TransformationMode scaleMode = m_pSettingsManager->getScaleMode();
  m_ui.zoomRatioSpinBox->setScaleMode(scaleMode);
  comboIndex = m_ui.scaleModeComboBox->findData((int)scaleMode);
  if (comboIndex != -1) m_ui.scaleModeComboBox->setCurrentIndex(comboIndex);

  connect(m_ui.zoomModeComboBox, SIGNAL(currentIndexChanged(int)), this, SLOT(slotZoomModeChanged()));
  connect(m_ui.zoomRatioSpinBox, SIGNAL(valueChanged(double)), this, SLOT(slotZoomRatioChanged(double)));
  connect(m_ui.scaleModeComboBox, SIGNAL(currentIndexChanged(int)), this, SLOT(slotScaleModeChanged()));

  m_ui.applySarCheckBox->setChecked(m_pSettingsManager->getApplySar());
  connect(m_ui.applySarCheckBox, &QCheckBox::toggled, this, &PreviewDialog::slotApplySarToggled);
}

// END OF void PreviewDialog::setUpZoomPanel()
//==============================================================================

void PreviewDialog::setUpTimeLinePanel()
{
  m_ui.timeLinePanel->setVisible(m_pSettingsManager->getTimeLinePanelVisible());

  m_ui.playButton->setDefaultAction(m_pActionPlay);
  m_ui.audioButton->setChecked(m_audioWithVideo);
  m_ui.audioButton->setEnabled(false);
  connect(m_ui.audioButton, &QToolButton::toggled, this, &PreviewDialog::slotToggleAudioWithVideo);
  // for audio alone and audio along with the picture
  m_ui.audioChannelsComboBox->addItem(tr("stereo"), false);
  m_ui.audioChannelsComboBox->addItem(tr("all"), true);
  m_playAllAudioChannels = m_pSettingsManager->getPlayAllAudioChannels();
  m_ui.audioChannelsComboBox->setCurrentIndex(m_playAllAudioChannels ? 1 : 0);
  connect(m_ui.audioChannelsComboBox, &QComboBox::currentIndexChanged, this, &PreviewDialog::slotAudioChannelsChanged);
  m_ui.timeLineCheckButton->setDefaultAction(m_pActionToggleTimeLinePanel);
  m_ui.timeStepForwardButton->setDefaultAction(m_pActionTimeStepForward);
  m_ui.timeStepBackButton->setDefaultAction(m_pActionTimeStepBack);

  m_ui.playFpsLimitModeComboBox->addItem(tr("From script"), (int)PlayFPSLimitMode::FromVideo);
  m_ui.playFpsLimitModeComboBox->addItem(tr("No limit"), (int)PlayFPSLimitMode::NoLimit);
  m_ui.playFpsLimitModeComboBox->addItem(tr("Custom"), (int)PlayFPSLimitMode::Custom);

  PlayFPSLimitMode playFpsLimitMode = m_pSettingsManager->getPlayFPSLimitMode();
  int comboIndex = m_ui.playFpsLimitModeComboBox->findData((int)playFpsLimitMode);
  if (comboIndex != -1) m_ui.playFpsLimitModeComboBox->setCurrentIndex(comboIndex);

  m_ui.playFpsLimitSpinBox->setLocale(QLocale("C"));
  double customFPS = m_pSettingsManager->getPlayFPSLimit();
  m_ui.playFpsLimitSpinBox->setValue(customFPS);

  slotSetPlayFPSLimit();

  m_ui.loadChaptersButton->setDefaultAction(m_pActionLoadChapters);
  m_ui.clearBookmarksButton->setDefaultAction(m_pActionClearBookmarks);
  m_ui.bookmarkCurrentFrameButton->setDefaultAction(m_pActionBookmarkCurrentFrame);
  m_ui.unbookmarkCurrentFrameButton->setDefaultAction(m_pActionUnbookmarkCurrentFrame);
  m_ui.goToPreviousBookmarkButton->setDefaultAction(m_pActionGoToPreviousBookmark);
  m_ui.goToNextBookmarkButton->setDefaultAction(m_pActionGoToNextBookmark);

  double timeStep = m_pSettingsManager->getTimeStep();
  m_ui.timeStepEdit->setTime(vsedit::secondsToQTime(timeStep));

  m_ui.timeLineModeComboBox->addItem(QIcon(":timeline.png"), tr("Time"), (int)TimeLineSlider::DisplayMode::Time);
  m_ui.timeLineModeComboBox->addItem(QIcon(":timeline_frames.png"), tr("Frames"), (int)TimeLineSlider::DisplayMode::Frames);

  TimeLineSlider::DisplayMode timeLineMode = m_pSettingsManager->getTimeLineMode();
  comboIndex = m_ui.timeLineModeComboBox->findData((int)timeLineMode);
  if (comboIndex != -1) m_ui.timeLineModeComboBox->setCurrentIndex(comboIndex);

  connect(m_ui.timeStepEdit, SIGNAL(timeChanged(const QTime &)), this, SLOT(slotTimeStepChanged(const QTime &)));
  connect(m_ui.timeLineModeComboBox, SIGNAL(currentIndexChanged(int)), this, SLOT(slotTimeLineModeChanged()));
  connect(m_ui.playFpsLimitModeComboBox, SIGNAL(currentIndexChanged(int)), this, SLOT(slotSetPlayFPSLimit()));
  connect(m_ui.playFpsLimitSpinBox, SIGNAL(valueChanged(double)), this, SLOT(slotSetPlayFPSLimit()));
}

// END OF void PreviewDialog::setUpTimeLinePanel()
//==============================================================================

void PreviewDialog::setUpCropPanel()
{
  m_ui.cropCheckButton->setDefaultAction(m_pActionToggleCropPanel);

  m_ui.cropModeComboBox->addItem(tr("Absolute"), (int)CropMode::Absolute);
  m_ui.cropModeComboBox->addItem(tr("Relative"), (int)CropMode::Relative);
  CropMode cropMode = m_pSettingsManager->getCropMode();
  int cropModeIndex = m_ui.cropModeComboBox->findData((int)cropMode);
  m_ui.cropModeComboBox->setCurrentIndex(cropModeIndex);
  slotCropModeChanged();

  m_ui.cropZoomRatioSpinBox->setValue(m_pSettingsManager->getCropZoomRatio());
  m_ui.cropPasteToScriptButton->setDefaultAction(m_pActionPasteCropSnippetIntoScript);
  m_ui.cropPanel->setVisible(false);

  connect(m_ui.cropModeComboBox, SIGNAL(currentIndexChanged(int)), this, SLOT(slotCropModeChanged()));
  connect(m_ui.cropLeftSpinBox, SIGNAL(valueChanged(int)), this, SLOT(slotCropLeftValueChanged(int)));
  connect(m_ui.cropTopSpinBox, SIGNAL(valueChanged(int)), this, SLOT(slotCropTopValueChanged(int)));
  connect(m_ui.cropWidthSpinBox, SIGNAL(valueChanged(int)), this, SLOT(slotCropWidthValueChanged(int)));
  connect(m_ui.cropHeightSpinBox, SIGNAL(valueChanged(int)), this, SLOT(slotCropHeightValueChanged(int)));
  connect(m_ui.cropRightSpinBox, SIGNAL(valueChanged(int)), this, SLOT(slotCropRightValueChanged(int)));
  connect(m_ui.cropBottomSpinBox, SIGNAL(valueChanged(int)), this, SLOT(slotCropBottomValueChanged(int)));
  connect(m_ui.cropZoomRatioSpinBox, SIGNAL(valueChanged(int)), this, SLOT(slotCropZoomRatioValueChanged(int)));
}

// END OF void PreviewDialog::setUpCropPanel()
//==============================================================================

bool PreviewDialog::requestShowFrame(int a_frameNumber)
{
  if (!m_pVapourSynthScriptProcessor->isInitialized()) return false;
  // the previous script is being freed for one that waits; its frames are no longer asked for
  if (m_deferredPreview) return false;

  if ((m_frameShown != -1) && (m_frameShown != m_frameExpected)) return false;

  m_pVapourSynthScriptProcessor->setPreviewSize(previewSizeForDisplay());
  m_pVapourSynthScriptProcessor->requestFrameAsync(a_frameNumber, m_outputIndex, true);
  return true;
}

// END OF bool PreviewDialog::requestShowFrame(int a_frameNumber)
//==============================================================================

void PreviewDialog::setPreviewPixmap()
{
  m_devicePixelRatio = window()->devicePixelRatioF();
  // nothing to show yet; scaling a null picture would make Qt warn, and that warning reaches Hybrid
  if (m_frameImage.isNull()) {
    m_ui.previewArea->setPixmap(QPixmap());
    return;
  }
  // only the display size is computed here: the preview area scales the unscaled frame, on the GPU where it can
  if (m_ui.cropPanel->isVisible()) {
    const QRect cropRect(m_ui.cropLeftSpinBox->value(), m_ui.cropTopSpinBox->value(), m_ui.cropWidthSpinBox->value(),
                         m_ui.cropHeightSpinBox->value());
    const int ratio = m_ui.cropZoomRatioSpinBox->value();
    const QSize displaySize = abs(ratio * m_devicePixelRatio - 1) < 1e-7 ? cropRect.size() : cropRect.size() * ratio;
    m_ui.previewArea->setFrame(frameImage(cropRect), displaySize, false, Qt::FastTransformation);
    return;
  }

  ZoomMode zoomMode = (ZoomMode)m_ui.zoomModeComboBox->currentData().toInt();
  if (zoomMode == ZoomMode::NoZoom) {
    // no zoom shows picture pixels 1:1; a sample aspect ratio stretches one side, bilinear so the columns stay even
    const QSize displaySize = sarFrameSize(m_frameImage.size());
    m_ui.previewArea->setFrame(m_frameImage, displaySize, true,
                               displaySize == m_frameImage.size() ? Qt::FastTransformation : Qt::SmoothTransformation);
    return;
  }

  Qt::TransformationMode scaleMode = (Qt::TransformationMode)m_ui.scaleModeComboBox->currentData().toInt();
  // from the picture's own size: the image may already be at display size
  const QSize native = sarFrameSize(nativeFrameSize());
  QSize displaySize;
  if (zoomMode == ZoomMode::FixedRatio) {
    double ratio = m_ui.zoomRatioSpinBox->value();
    displaySize = QSize(int(native.width() * ratio), int(native.height() * ratio));
  }
  else {
    QRect previewRect = m_ui.previewArea->geometry();
    int cropSize = m_ui.previewArea->frameWidth() * 2;
    displaySize = native.scaled(int(previewRect.width() * m_devicePixelRatio) - cropSize,
                                int(previewRect.height() * m_devicePixelRatio) - cropSize, Qt::KeepAspectRatio);
  }
  if (displaySize.isEmpty()) return;
  m_ui.previewArea->setFrame(m_frameImage, displaySize, true, scaleMode);
}

// END OF bool void PreviewDialog::setPreviewPixmap()
//==============================================================================

QSize PreviewDialog::nativeFrameSize()
{
  const VSVideoInfo *vi = m_nodeInfo.count(m_outputIndex) ? m_nodeInfo[m_outputIndex].getAsVideo() : nullptr;
  if (vi && vi->width > 0 && vi->height > 0) return QSize(vi->width, vi->height);
  return m_frameImage.size();
}

QSize PreviewDialog::sarFrameSize(const QSize &a_native) const
{
  if (!m_ui.applySarCheckBox->isChecked() || m_sarNum <= 0 || m_sarDen <= 0 || m_sarNum == m_sarDen || a_native.isEmpty())
    return a_native;
  // the longer side grows, so no picture line is lost: wide pixels widen the picture, tall ones heighten it
  if (m_sarNum > m_sarDen)
    return QSize(int(std::lround(double(a_native.width()) * double(m_sarNum) / double(m_sarDen))), a_native.height());
  return QSize(a_native.width(), int(std::lround(double(a_native.height()) * double(m_sarDen) / double(m_sarNum))));
}

bool PreviewDialog::updateSampleAspectRatio(const VSFrame *a_cpFrame)
{
  int64_t num = 0;
  int64_t den = 0;
  if (a_cpFrame && m_cpVSAPI->getFrameType(a_cpFrame) == mtVideo) {
    const VSMap *props = m_cpVSAPI->getFramePropertiesRO(a_cpFrame);
    int errNum = 0;
    int errDen = 0;
    num = m_cpVSAPI->mapGetInt(props, "_SARNum", 0, &errNum);
    den = m_cpVSAPI->mapGetInt(props, "_SARDen", 0, &errDen);
    // 0/0 or a missing half means "unknown" in VapourSynth: square pixels
    if (errNum || errDen || num <= 0 || den <= 0) num = den = 0;
  }
  if (num == m_sarNum && den == m_sarDen) return false;

  const QSize native = nativeFrameSize();
  const QSize before = sarFrameSize(native);
  m_sarNum = num;
  m_sarDen = den;
  m_ui.applySarCheckBox->setToolTip(
    m_sarNum > 0 ? tr("Show the picture with its sample aspect ratio %1:%2 (_SARNum/_SARDen)").arg(m_sarNum).arg(m_sarDen)
                 : tr("Show the picture with its sample aspect ratio (_SARNum/_SARDen); this frame has none"));
  return sarFrameSize(native) != before;
}

void PreviewDialog::slotApplySarToggled(bool a_apply)
{
  m_pSettingsManager->setApplySar(a_apply);
  updatePreviewSize();
  setPreviewPixmap();
}

// native for the crop panel (its coordinates are picture pixels), no zoom and any enlargement; the fit size otherwise
QSize PreviewDialog::previewSizeForDisplay()
{
  const QSize native = nativeFrameSize();
  if (native.isEmpty() || m_ui.cropPanel->isVisible()) return QSize();
  // the display size includes the sample aspect ratio; the node only shrinks when both sides end up smaller
  const QSize shown = sarFrameSize(native);
  const ZoomMode zoomMode = (ZoomMode)m_ui.zoomModeComboBox->currentData().toInt();
  QSize size;
  if (zoomMode == ZoomMode::FixedRatio) {
    const double ratio = m_ui.zoomRatioSpinBox->value();
    if (ratio >= 1.0) return QSize();
    size = QSize(int(shown.width() * ratio), int(shown.height() * ratio));
  }
  else if (zoomMode == ZoomMode::FitToFrame) {
    const double ratio = window()->devicePixelRatioF();
    const QRect previewRect = m_ui.previewArea->geometry();
    const int cropSize = m_ui.previewArea->frameWidth() * 2;
    size = shown.scaled(int(previewRect.width() * ratio) - cropSize, int(previewRect.height() * ratio) - cropSize, Qt::KeepAspectRatio);
  }
  else {
    return QSize();
  }
  if (size.isEmpty() || size.width() >= native.width() || size.height() >= native.height()) return QSize();
  return size;
}

void PreviewDialog::updatePreviewSize()
{
  if (!m_pVapourSynthScriptProcessor->setPreviewSize(previewSizeForDisplay())) return;
  if (!m_playing && !m_currentIsAudio && m_frameShown >= 0) requestShowFrame(m_frameExpected);
}

// END OF void PreviewDialog::updatePreviewSize()
//==============================================================================

QImage PreviewDialog::frameImage(const QRect &a_crop) const
{
  return a_crop.isNull() ? m_frameImage : m_frameImage.copy(a_crop);
}

// END OF QImage PreviewDialog::frameImage(const QRect & a_crop) const
//==============================================================================

void PreviewDialog::recalculateCropMods()
{
  QSpinBox *cropSpinBoxes[] = {m_ui.cropLeftSpinBox,   m_ui.cropTopSpinBox,   m_ui.cropWidthSpinBox,
                               m_ui.cropHeightSpinBox, m_ui.cropRightSpinBox, m_ui.cropBottomSpinBox};

  for (QSpinBox *pSpinBox : cropSpinBoxes) {
    int value = pSpinBox->value();
    if (value == 0)
      pSpinBox->setSuffix("");
    else {
      int sizeMod = vsedit::mod(value);
      pSpinBox->setSuffix(QString(" |%1|").arg(sizeMod));
    }
  }
}

// END OF void PreviewDialog::recalculateCropMods()
//==============================================================================

void PreviewDialog::resetCropSpinBoxes()
{
  BEGIN_CROP_VALUES_CHANGE
  resetCropSpinBoxesUnguarded();
  END_CROP_VALUES_CHANGE
}

void PreviewDialog::resetCropSpinBoxesUnguarded()
{
  const VSVideoInfo *vi = m_nodeInfo[m_outputIndex].getAsVideo();
  if (!vi) return;

  m_ui.cropLeftSpinBox->setMaximum(vi->width - 1);
  m_ui.cropLeftSpinBox->setValue(0);
  m_ui.cropTopSpinBox->setMaximum(vi->height - 1);
  m_ui.cropTopSpinBox->setValue(0);

  m_ui.cropWidthSpinBox->setMaximum(vi->width);
  m_ui.cropWidthSpinBox->setValue(vi->width);
  m_ui.cropHeightSpinBox->setMaximum(vi->height);
  m_ui.cropHeightSpinBox->setValue(vi->height);

  m_ui.cropRightSpinBox->setMaximum(vi->width - 1);
  m_ui.cropRightSpinBox->setValue(0);
  m_ui.cropBottomSpinBox->setMaximum(vi->height - 1);
  m_ui.cropBottomSpinBox->setValue(0);

  recalculateCropMods();
}

// END OF void PreviewDialog::resetCropSpinBoxes()
//==============================================================================

void PreviewDialog::setCurrentFrame(const VSFrame *a_cpOutputFrame, const VSFrame *a_cpPreviewFrame)
{
  Q_ASSERT(m_cpVSAPI);
  m_cpVSAPI->freeFrame(m_cpFrame);
  m_cpFrame = a_cpOutputFrame;
  // Copy clip and scene names
  const VSMap *props = m_cpVSAPI->getFramePropertiesRO(m_cpFrame);
  int err;
  bool toChangeTitle = m_toChangeTitle;
  const char *clipName = m_cpVSAPI->mapGetData(props, "Name", 0, &err);
  if (m_clipName != clipName)  // can be nullptr?
  {
    m_clipName = QString(clipName ? clipName : "");
    toChangeTitle = true;
  }
  const char *sceneName = m_cpVSAPI->mapGetData(props, "SceneName", 0, &err);
  if (m_sceneName != sceneName) {
    m_sceneName = QString(sceneName ? sceneName : "");
    toChangeTitle = true;
  }
  double absoluteTime = m_cpVSAPI->mapGetFloat(props, "_AbsoluteTime", 0, &err);
  if (!err) {
    QString absTimeStr = vsedit::timeToString(absoluteTime);
    if (m_absoluteTime != absTimeStr) {
      m_absoluteTime = absTimeStr;
      toChangeTitle = true;
    }
  }
  else {
    if (!m_absoluteTime.isEmpty()) m_toChangeTitle = true;
    m_absoluteTime = "";
  }
  if (toChangeTitle) {
    m_toChangeTitle = false;
    setTitle();
  }
  // before the picture is sized; a new ratio also changes the size the preview node converts to (after this frame)
  if (updateSampleAspectRatio(m_cpFrame)) QTimer::singleShot(0, this, [this]() { updatePreviewSize(); });
  if (m_cpPreviewFrame) {
    m_cpVSAPI->freeFrame(m_cpPreviewFrame);
    m_cpPreviewFrame = nullptr;
  }
  m_frameImage = imageFromRGB(a_cpPreviewFrame);
  m_framePixmap = QPixmap();
  m_cpPreviewFrame = a_cpPreviewFrame;
  setPreviewPixmap();
  QPointF pixelPos = m_ui.previewArea->pixelPosition();
  m_ui.previewArea->checkMouseOverPreview(pixelPos);
  updateFrameProps(false);
}

// END OF void PreviewDialog::setCurrentFrame(
//		const VSFrame * a_cpOutputFrame,
//		const VSFrame * a_cpPreviewFrame)
//==============================================================================

void PreviewDialog::updateFrameProps(bool a_forced)
{
  if (a_forced || (isVisible() && m_cpFrame)) {
    QString props = m_pVapourSynthScriptProcessor->framePropsString(m_cpFrame);
    QString info = QString("Index %1 | Frame %2 \n\n").arg(m_outputIndex).arg(m_frameExpected);
    m_pFramePropsPanel->setText(info + props + QString("\n"));
  }
}

// END OF void PreviewDialog::updateFrameProps(bool a_forced)
//==============================================================================

double PreviewDialog::valueAtPoint(size_t a_x, size_t a_y, int a_plane)
{
  Q_ASSERT(m_cpVSAPI);

  if (!m_cpFrame) return 0.0;

  const VSVideoFormat *cpFormat = m_cpVSAPI->getVideoFrameFormat(m_cpFrame);

  Q_ASSERT((a_plane >= 0) && (a_plane < cpFormat->numPlanes));

  const uint8_t *cpPlane = m_cpVSAPI->getReadPtr(m_cpFrame, a_plane);

  size_t x = a_x;
  size_t y = a_y;

  if (a_plane != 0) {
    x = (a_x >> cpFormat->subSamplingW);
    y = (a_y >> cpFormat->subSamplingH);
  }
  int stride = m_cpVSAPI->getStride(m_cpFrame, a_plane);
  const uint8_t *cpLine = cpPlane + y * stride;

  double value = 0.0;

  if (cpFormat->sampleType == stInteger) {
    if (cpFormat->bytesPerSample == 1)
      value = (double)cpLine[x];
    else if (cpFormat->bytesPerSample == 2)
      value = (double)((uint16_t *)cpLine)[x];
    else if (cpFormat->bytesPerSample == 4)
      value = (double)((uint32_t *)cpLine)[x];
  }
  else if (cpFormat->sampleType == stFloat) {
    if (cpFormat->bytesPerSample == 2) {
      vsedit::FP16 half;
      half.u = ((uint16_t *)cpLine)[x];
      vsedit::FP32 single = vsedit::halfToSingle(half);
      value = (double)single.f;
    }
    else if (cpFormat->bytesPerSample == 4)
      value = (double)((float *)cpLine)[x];
  }

  return value;
}

// END OF double PreviewDialog::valueAtPoint(size_t a_x, size_t a_y,
//		int a_plane)
//==============================================================================

void PreviewDialog::previewValueAtPoint(size_t a_x, size_t a_y, int a_ret[])
{
  // Read RGB values on screen from packed Gray8

  if (!m_cpPreviewFrame) return;

  const VSMap *props = m_cpVSAPI->getFramePropertiesRO(m_cpPreviewFrame);
  enum p2p_packing packing_fmt = static_cast<p2p_packing>(m_cpVSAPI->mapGetInt(props, "PackingFormat", 0, nullptr));
  bool is_10_bits = (packing_fmt == p2p_rgb30);
  if (!is_10_bits) { Q_ASSERT(packing_fmt == p2p_argb32); }

  const uint8_t *cpPlane = m_cpVSAPI->getReadPtr(m_cpPreviewFrame, 0);

  // the preview frame may be scaled down to the display size: picture coordinates are mapped onto it
  size_t x = a_x;
  size_t y = a_y;
  // the packed frame is Gray8 with four bytes per pixel
  const int previewWidth = m_cpVSAPI->getFrameWidth(m_cpPreviewFrame, 0) / 4;
  const int previewHeight = m_cpVSAPI->getFrameHeight(m_cpPreviewFrame, 0);
  if (previewWidth <= 0 || previewHeight <= 0) return;
  if (m_cpFrame) {
    const int width = m_cpVSAPI->getFrameWidth(m_cpFrame, 0);
    const int height = m_cpVSAPI->getFrameHeight(m_cpFrame, 0);
    if (width > 0 && width != previewWidth) x = (size_t)((double)a_x * previewWidth / width);
    if (height > 0 && height != previewHeight) y = (size_t)((double)a_y * previewHeight / height);
  }
  if (x >= (size_t)previewWidth) x = previewWidth - 1;
  if (y >= (size_t)previewHeight) y = previewHeight - 1;

  int stride = m_cpVSAPI->getStride(m_cpPreviewFrame, 0);
  const uint8_t *cpLoc = cpPlane + y * stride + x * 4;

  // libp2p will handle endianness
  p2p_buffer_param p = {};
  p.width = 1;
  p.height = 1;
  p.packing = packing_fmt;
  p.src[0] = cpLoc;
  p.src_stride[0] = 1;
  if (is_10_bits) {
    uint16_t unpacked[3];
    for (int plane = 0; plane < 3; ++plane) {
      p.dst[plane] = &unpacked[plane];
      p.dst_stride[plane] = 1;
    }
    p2p_unpack_frame(&p, 0);
    for (int plane = 0; plane < 3; ++plane) { a_ret[plane] = static_cast<int>(unpacked[plane]); }
  }
  else {
    uint8_t unpacked[3];
    for (int plane = 0; plane < 3; ++plane) {
      p.dst[plane] = &unpacked[plane];
      p.dst_stride[plane] = 1;
    }
    p2p_unpack_frame(&p, 0);
    for (int plane = 0; plane < 3; ++plane) { a_ret[plane] = static_cast<int>(unpacked[plane]); }
  }
}

// END OF void PreviewDialog::previewValueAtPoint(size_t a_x, size_t a_y,
//		int a_ret[])
//==============================================================================

QImage PreviewDialog::imageFromRGB(const VSFrame *a_cpFrame)
{
  if ((!m_cpVSAPI) || (!a_cpFrame)) return QImage();

  const VSVideoFormat *cpFormat = m_cpVSAPI->getVideoFrameFormat(a_cpFrame);
  Q_ASSERT(cpFormat);
  int wwidth = m_cpVSAPI->getFrameWidth(a_cpFrame, 0);

  if ((cpFormat->colorFamily != cfGray) || (cpFormat->bitsPerSample != 8) || (wwidth % 4)) {
    QString errorString = tr(
      "Error forming pixmap from frame. "
      "Expected format Gray8 with width divisible by 4. ");
    emit signalWriteLogMessage(mtCritical, errorString);
    return QImage();
  }

  const VSMap *props = m_cpVSAPI->getFramePropertiesRO(a_cpFrame);
  enum p2p_packing packing_fmt = static_cast<p2p_packing>(m_cpVSAPI->mapGetInt(props, "PackingFormat", 0, nullptr));
  bool is_10_bits;
  if (packing_fmt == p2p_rgb30) { is_10_bits = true; }
  else if (packing_fmt == p2p_argb32) {
    is_10_bits = false;
  }
  else {
    QString errorString = tr(
      "Error forming pixmap from frame. "
      "Expected frame being packed from RGB24 or RGB30.");
    emit signalWriteLogMessage(mtCritical, errorString);
    return QImage();
  }

  int width = wwidth / 4;
  int height = m_cpVSAPI->getFrameHeight(a_cpFrame, 0);
  int stride = m_cpVSAPI->getStride(a_cpFrame, 0);

  const uint8_t *pData = m_cpVSAPI->getReadPtr(a_cpFrame, 0);
  // no copy: the image keeps its own reference to the frame and frees it with the last QImage that shares the data
  FrameHolder *holder = new FrameHolder{m_cpVSAPI, m_cpVSAPI->addFrameRef(a_cpFrame)};
  return QImage(reinterpret_cast<const uchar *>(pData), width, height, stride, is_10_bits ? QImage::Format_RGB30 : QImage::Format_ARGB32,
                &PreviewDialog::releaseFrameHolder, holder);
}

void PreviewDialog::releaseFrameHolder(void *a_pInfo)
{
  FrameHolder *holder = static_cast<FrameHolder *>(a_pInfo);
  holder->api->freeFrame(holder->frame);
  delete holder;
}

QPixmap PreviewDialog::framePixmap()
{
  if (m_framePixmap.isNull() && !m_frameImage.isNull()) {
    QImage image = m_frameImage;
    // the preview arrives at display size while the picture is larger than the window: the snapshot needs the native picture
    if (image.size() != nativeFrameSize() && m_frameShown >= 0) {
      const VSFrame *cpFrame = m_pVapourSynthScriptProcessor->previewFrameNative(m_frameShown, m_outputIndex);
      if (cpFrame) {
        image = imageFromRGB(cpFrame);
        m_cpVSAPI->freeFrame(cpFrame);
      }
    }
    m_framePixmap = QPixmap::fromImage(image, Qt::NoFormatConversion);
    m_framePixmap.setDevicePixelRatio(m_devicePixelRatio);
  }
  return m_framePixmap;
}

// END OF QImage PreviewDialog::imageFromRGB(
//		const VSFrame * a_cpFrame)
//==============================================================================

void PreviewDialog::setTitle()
{
  QString l_scriptName = scriptName();
  QString scriptNameTitle = l_scriptName.isEmpty() ? tr("(Untitled)") : l_scriptName;
  if (m_scriptTextChanged) scriptNameTitle = scriptNameTitle + "*";
  QString title = tr("Preview - Index %1 | ").arg(m_outputIndex);
  if (!m_clipName.isEmpty()) title = title + tr("Name: %1 | ").arg(m_clipName);
  if (!m_sceneName.isEmpty()) title = title + tr("Scene: %1 | ").arg(m_sceneName);
  if (!m_absoluteTime.isEmpty()) title = title + tr("Abs Time: %1 | ").arg(m_absoluteTime);
  title = title + scriptNameTitle;
  setWindowTitle(title);
}

// END OF void PreviewDialog::setTitle()
//==============================================================================

qlonglong PreviewDialog::frameToTimestamp(int a_frame)
{
  if (m_fpsDen == 0 || m_fpsNum == 0) return 0;
  return a_frame * m_fpsDen * 1000 / m_fpsNum;
}

int PreviewDialog::timestampToFrame(qlonglong a_timestamp)
{
  if (m_fpsDen == 0 || m_fpsNum == 0) return 0;
  return std::round((double)a_timestamp * m_fpsNum / m_fpsDen / 1000);
}

void PreviewDialog::setExpectedFrame(int a_frame)
{
  m_frameExpected = a_frame;
  m_frameTimestampExpected = frameToTimestamp(m_frameExpected);
}

void PreviewDialog::saveTimelineBookmarks()
{
  QString l_scriptName = scriptName();
  if (l_scriptName.isEmpty()) return;

  QString bookmarksFilePath = l_scriptName + QString(TIMELINE_BOOKMARKS_FILE_SUFFIX);
  QFile bookmarksFile(bookmarksFilePath);
  if (!bookmarksFile.open(QIODevice::WriteOnly)) return;

  std::set<int> bookmarks = m_ui.frameNumberSlider->bookmarks();
  QStringList bookmarksStringList;
  for (int i : bookmarks) bookmarksStringList += QString::number(i);

  QString bookmarksString = bookmarksStringList.join(", ");
  bookmarksFile.write(bookmarksString.toUtf8());
  bookmarksFile.close();
}

// END OF void PreviewDialog::saveTimelineBookmarks()
//==============================================================================

void PreviewDialog::loadTimelineBookmarks()
{
  std::set<int> bookmarks;

  QString l_scriptName = scriptName();
  if (l_scriptName.isEmpty()) {
    m_ui.frameNumberSlider->setBookmarks(bookmarks);
    return;
  }

  QString bookmarksFilePath = l_scriptName + QString(TIMELINE_BOOKMARKS_FILE_SUFFIX);
  QFile bookmarksFile(bookmarksFilePath);
  if (!bookmarksFile.open(QIODevice::ReadOnly)) {
    m_ui.frameNumberSlider->setBookmarks(bookmarks);
    return;
  }

  QString bookmarksString = tr(bookmarksFile.readAll().data());
  bookmarksFile.close();

  QStringList bookmarksStringList = bookmarksString.split(",");
  for (const QString &string : bookmarksStringList) {
    bool converted = false;
    int i = string.simplified().toInt(&converted);
    if (converted) bookmarks.insert(i);
  }

  m_ui.frameNumberSlider->setBookmarks(bookmarks);
}

// END OF void PreviewDialog::loadTimelineBookmarks()
//==============================================================================

void PreviewDialog::saveGeometryDelayed()
{
  QApplication::processEvents();
  if (!isMaximized()) {
    m_windowGeometry = saveGeometry();
    m_pGeometrySaveTimer->start();
  }
}

// END OF void PreviewDialog::saveGeometryDelayed()
//==============================================================================

FramePropsPanel::FramePropsPanel(SettingsManager *a_pSettingsManager, PreviewDialog *a_pFakeParent)
{
  m_pFakeParent = a_pFakeParent;

  setWindowModality(Qt::NonModal);
  setWindowTitle(QString("Frame Properties"));
  QFont font = a_pSettingsManager->getTextFormat(TEXT_FORMAT_ID_COMMON_SCRIPT_TEXT).font();
  setFont(font);
  vsedit::disableFontKerning(this);
  setAlignment(Qt::AlignmentFlag::AlignTop);
  setTextInteractionFlags(Qt::TextSelectableByMouse);
  setCursor(QCursor(Qt::IBeamCursor));

  setVisible(false);

  setHideAction(a_pSettingsManager);
}

void FramePropsPanel::keyPressEvent(QKeyEvent *a_pEvent)
{
  if (a_pEvent->modifiers() != Qt::NoModifier)
    QTextEdit::keyPressEvent(a_pEvent);
  else if (a_pEvent->key() == Qt::Key_Escape)
    setVisible(false);
  else
    m_pFakeParent->keyPressEvent(a_pEvent);
}

void FramePropsPanel::setHideAction(SettingsManager *a_pSettingsManager)
{
  m_pActionHide = a_pSettingsManager->createStandardAction(ACTION_ID_TOGGLE_FRAME_PROPS, this);
  m_pActionHide->setCheckable(false);
  QKeySequence hotkey = a_pSettingsManager->getHotkey(m_pActionHide->data().toString());
  m_pActionHide->setShortcut(hotkey);
  connect(m_pActionHide, SIGNAL(triggered()), this, SLOT(slotHide()));
  addAction(m_pActionHide);
}

// False when cropping on has no video output to size against - before a preview, or for audio. Off always works.
bool PreviewDialog::ipcAdjustCrop(const QString &cropping, const int cropLeft, const int cropRight, const int cropTop, const int cropBottom)
{
  const bool crop = (cropping == "on");

  const VSVideoInfo *vi = nullptr;
  if (crop) {
    const auto it = m_nodeInfo.find(m_outputIndex);
    if (it != m_nodeInfo.end()) vi = it->second.getAsVideo();
    if (vi == nullptr) return false;
  }

  // BEGIN_CROP_VALUES_CHANGE cannot be used here: it expands to a bare "return;"
  if (m_changingCropValues) return false;
  m_changingCropValues = true;

  m_ui.cropCheckButton->setChecked(crop);
  this->slotToggleCropPanelVisible(crop);
  m_ui.cropCheckButton->setEnabled(!crop);
  if (!crop) {
    // not resetCropSpinBoxes(): we hold the guard, so its own BEGIN_CROP_VALUES_CHANGE would do nothing
    this->resetCropSpinBoxesUnguarded();
  }
  else {
    int width = vi->width;
    int height = vi->height;
    m_ui.cropLeftSpinBox->setMaximum(width - 1);
    m_ui.cropLeftSpinBox->setValue(cropLeft);
    m_ui.cropTopSpinBox->setMaximum(height - 1);
    m_ui.cropTopSpinBox->setValue(cropTop);
    m_ui.cropRightSpinBox->setMaximum(width - 1);
    m_ui.cropRightSpinBox->setValue(cropRight);
    m_ui.cropBottomSpinBox->setMaximum(height - 1);
    m_ui.cropBottomSpinBox->setValue(cropBottom);

    m_ui.cropWidthSpinBox->setMaximum(width - 1);
    m_ui.cropWidthSpinBox->setValue(width - cropLeft - cropRight);
    m_ui.cropHeightSpinBox->setMaximum(height);
    m_ui.cropHeightSpinBox->setValue(height - cropTop - cropBottom);
  }
  this->recalculateCropMods();
  this->setPreviewPixmap();
  m_changingCropValues = false;
  return true;
}

QString PreviewDialog::ipcJumpToFrame(int a_frame)
{
  // a jump sent after a script that still waits is meant for that script: it is shown once it is loaded
  if (m_deferredPreview) {
    m_jumpAfterPreview = a_frame;
    return QString();
  }

  const auto it = m_nodeInfo.find(m_outputIndex);
  if (it == m_nodeInfo.end() || !m_pVapourSynthScriptProcessor->isInitialized()) return QString("jumpTo needs a loaded script!");

  const int numFrames = it->second.numFrames();
  if (numFrames <= 0) return QString("jumpTo: output %1 has no frames!").arg(m_outputIndex);

  QString note;
  int frame = a_frame;
  if (frame < 0) frame = numFrames + frame;  // -1 is the last frame, as in the Jump to frame dialog
  if (frame < 0 || frame >= numFrames) {
    frame = std::clamp(frame, 0, numFrames - 1);
    note = QString("jumpTo: frame %1 is outside 0..%2 of output %3, showing %4").arg(a_frame).arg(numFrames - 1).arg(m_outputIndex).arg(frame);
  }

  // playback jumps at once: slotShowFrame() restarts it, audio included, at the new frame
  if (m_playing) {
    m_pendingJumpFrame = -1;
    slotShowFrame(frame, true);
    return note;
  }

  // a frame still being computed would make the request fail or show the older frame last, so it waits for it
  m_pendingJumpFrame = frame;
  applyPendingJump();
  return note;
}

void PreviewDialog::applyPendingJump()
{
  if (m_pendingJumpFrame < 0 || m_playing) return;
  if (busy()) return;
  if ((m_frameShown != -1) && (m_frameShown != m_frameExpected)) return;

  const int frame = m_pendingJumpFrame;
  m_pendingJumpFrame = -1;
  slotShowFrame(frame, true);
}

int PreviewDialog::getScrollX() const { return m_ui.previewArea->horizontalScrollBar()->value(); }

int PreviewDialog::getScrollY() const { return m_ui.previewArea->verticalScrollBar()->value(); }

void FramePropsPanel::setVisible(bool visible)
{
  if (visible)
    resize(m_widgetWidth, m_widgetHeight);
  else {
    m_widgetWidth = width();
    m_widgetHeight = height();
  }
  QWidget::setVisible(visible);
}
