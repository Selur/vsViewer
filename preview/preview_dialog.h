#ifndef PREVIEWDIALOG_H_INCLUDED
#define PREVIEWDIALOG_H_INCLUDED

#include <ui_preview_dialog.h>

#include "common-src/chrono.h"
#include "common-src/settings/settings_definitions.h"
#include "vapoursynth/vs_script_processor_dialog.h"

#include <QIcon>
#include <QPixmap>
#include <QTextEdit>
#include <QAudioSink>
#include <QIODevice>
#include <chrono>
#include <map>
#include <optional>
#include <vector>

class QEvent;
class QMoveEvent;
class QResizeEvent;
class QShowEvent;
class QKeyEvent;
class QMenu;
class QActionGroup;
class QAction;
class QTimer;
class SettingsManager;
class SettingsDialog;
class PreviewAdvancedSettingsDialog;
class VSNodeInfo;
class FramePropsPanel;

extern const char TIMELINE_BOOKMARKS_FILE_SUFFIX[];

class PreviewDialog : public VSScriptProcessorDialog
{
    Q_OBJECT

    struct AudioFrame {
        int number;
        int outputIndex;
        QByteArray data;

        AudioFrame();
        AudioFrame(int a_number, int a_outputIndex, QByteArray a_data);
        bool valid() const { return !!data.size(); }
        bool operator==(const AudioFrame& a_other) const;
    };

  public:
    PreviewDialog(SettingsManager* a_pSettingsManager, VSScriptLibrary* a_pVSScriptLibrary, bool a_inPreviewer = false,
                  QWidget* a_pParent = nullptr);
    virtual ~PreviewDialog();

    virtual void setScriptName(const QString& a_scriptName) override;

    /// Loads the script; while frame requests of the previous script still run, it loads once they are done.
    void previewScript(const QString& a_script, const QString& a_scriptName);

    /// True while a script waits for the frame requests of the previous one (see previewScript()).
    bool previewDeferred() const { return m_deferredPreview; }

    bool busy() const { return VSScriptProcessorDialog::busy(m_outputIndex); }

    /// Returns false when there is nothing to crop - see the implementation.
    bool ipcAdjustCrop(const QString& cropping, const int cropLeft, const int cropRight, const int cropTop, const int cropBottom);
    /// Shows frame a_frame of the current output (negative counts from the end); waits while a frame is computed.
    /// Returns the note to send back, empty when the frame is shown or queued as asked.
    QString ipcJumpToFrame(int a_frame);
    int getScrollX() const;
    int getScrollY() const;

  signals:

    void signalPasteIntoScriptAtNewLine(const QString& a_line);
    void signalPasteIntoScriptAtCursor(const QString& a_line);
    /// A script that waited for the previous one's frame requests has been loaded, or failed to load.
    void signalDeferredPreviewDone(bool a_loaded);

  public slots:

    void slotScriptTextChanged();

  protected slots:

    virtual void slotReceiveFrame(int a_frameNumber, int a_outputIndex, const VSFrame* a_cpOutputFrame,
                                  const VSFrame* a_cpPreviewFrame) override;

    virtual void slotFrameRequestDiscarded(int a_frameNumber, int a_outputIndex, const QString& a_reason) override;

    virtual void slotScriptProcessorFinalized() override;

    void slotShowFrame(int a_frameNumber, bool a_refreshCache = true);

    void slotSaveSnapshot();

    void slotToggleZoomPanelVisible(bool a_zoomPanelVisible);

    void slotZoomModeChanged();

    void slotZoomRatioChanged(double a_zoomRatio);

    void slotScaleModeChanged();

    void slotApplySarToggled(bool a_apply);

    void slotToggleCropPanelVisible(bool a_cropPanelVisible);

    void slotCropModeChanged();

    void slotCropLeftValueChanged(int a_value);

    void slotCropTopValueChanged(int a_value);

    void slotCropWidthValueChanged(int a_value);

    void slotCropHeightValueChanged(int a_value);

    void slotCropRightValueChanged(int a_value);

    void slotCropBottomValueChanged(int a_value);

    void slotCropZoomRatioValueChanged(int a_cropZoomRatio);

    void slotPasteCropSnippetIntoScript();

    void slotCallAdvancedSettingsDialog();

    void slotToggleTimeLinePanelVisible(bool a_timeLinePanelVisible);

    void slotTimeLineModeChanged();

    void slotTimeStepChanged(const QTime& a_time);

    void slotTimeStepForward();

    void slotTimeStepBack();

    void slotSettingsChanged();

    void slotPreviewAreaSizeChanged();

    void slotPreviewAreaCtrlWheel(QPoint a_angleDelta);

    void slotPreviewAreaMouseMiddleButtonReleased();

    void slotPreviewAreaMouseRightButtonReleased();

    void slotPreviewAreaMouseOverPoint(double a_pX, double a_pY);

    void slotFrameToClipboard();

    void slotAdvancedSettingsChanged();

    void slotToggleColorPicker(bool a_colorPickerVisible);

    void slotSetPlayFPSLimit();

    void slotPlay(bool a_play);

    void slotProcessPlayQueue();
    void slotProcessAudioPlayQueue();
    void slotToggleAudioWithVideo(bool a_on);
    void slotAudioChannelsChanged();
    void slotFeedAudioWithVideo();

    void slotLoadChapters();
    void slotClearBookmarks();
    void slotBookmarkCurrentFrame();
    void slotUnbookmarkCurrentFrame();
    void slotGoToPreviousBookmark();
    void slotGoToNextBookmark();

    void slotPasteShownFrameNumberIntoScript();

    void slotSaveGeometry();

    void slotJumpToFrame();

    void slotToggleFrameProps();

    void slotSwitchOutputIndex(int a_outputIndex);

    void slotEnableSwitchOutputIndex(bool a_idle);

    void setOutputIndex(int a_index);

#define SLOT_SWITCH_OUTPUT_INDEX(a) \
    void slotSwitchOutputIndex##a() { setOutputIndex(a); }

    SLOT_SWITCH_OUTPUT_INDEX(0)
    SLOT_SWITCH_OUTPUT_INDEX(1)
    SLOT_SWITCH_OUTPUT_INDEX(2)
    SLOT_SWITCH_OUTPUT_INDEX(3)
    SLOT_SWITCH_OUTPUT_INDEX(4)
    SLOT_SWITCH_OUTPUT_INDEX(5)
    SLOT_SWITCH_OUTPUT_INDEX(6)
    SLOT_SWITCH_OUTPUT_INDEX(7)
    SLOT_SWITCH_OUTPUT_INDEX(8)
    SLOT_SWITCH_OUTPUT_INDEX(9)
    SLOT_SWITCH_OUTPUT_INDEX(10)
    SLOT_SWITCH_OUTPUT_INDEX(11)
    SLOT_SWITCH_OUTPUT_INDEX(12)
    SLOT_SWITCH_OUTPUT_INDEX(13)
    SLOT_SWITCH_OUTPUT_INDEX(14)
    SLOT_SWITCH_OUTPUT_INDEX(15)
    SLOT_SWITCH_OUTPUT_INDEX(16)
    SLOT_SWITCH_OUTPUT_INDEX(17)
    SLOT_SWITCH_OUTPUT_INDEX(18)
    SLOT_SWITCH_OUTPUT_INDEX(19)

#undef SLOT_SWITCH_OUTPUT_INDEX

    void slotSwitchToPreviousOutputIndex();
    void slotSwitchToNextOutputIndex();

  protected:
    friend class FramePropsPanel;

    virtual void stopAndCleanUp() override;

    void moveEvent(QMoveEvent* a_pEvent) override;

    void resizeEvent(QResizeEvent* a_pEvent) override;

    void changeEvent(QEvent* a_pEvent) override;

    void showEvent(QShowEvent* a_pEvent) override;

    // applies the 10 bit setting (Auto checks the monitor); true when the output changed
    bool updateHighBitDepthOutput();

    void closeEvent(QCloseEvent* a_pEvent) override;

    void keyPressEvent(QKeyEvent* a_pEvent) override;

    void createActionsAndMenus();

    void setUpZoomPanel();

    void setUpTimeLinePanel();

    void setUpCropPanel();

    bool requestShowFrame(int a_frameNumber);

    void setPreviewPixmap();

    // the picture's own size from the node, the current image when the node has no fixed size
    QSize nativeFrameSize();
    // a_native with the sample aspect ratio applied (one side made longer, never shorter); a_native when it is off
    QSize sarFrameSize(const QSize& a_native) const;
    // reads _SARNum/_SARDen of the frame; true when the ratio in use changed
    bool updateSampleAspectRatio(const VSFrame* a_cpFrame);
    // sample aspect ratio of the current frame; 0/0 when the frame has none (or an invalid one)
    int64_t m_sarNum = 0;
    int64_t m_sarDen = 0;
    // the size the preview node converts to: the display size when the picture is larger, else empty for native
    QSize previewSizeForDisplay();
    // hands the display size to the processor and shows the current frame again when it changed
    void updatePreviewSize();

    void recalculateCropMods();

    void resetCropSpinBoxes();

    /// Body of resetCropSpinBoxes() for callers already holding the m_changingCropValues guard
    void resetCropSpinBoxesUnguarded();

    qlonglong frameToTimestamp(int a_frame);
    int timestampToFrame(qlonglong a_timestamp);

    void setExpectedFrame(int a_frame);

    void setCurrentFrame(const VSFrame* a_cpOutputFrame, const VSFrame* a_cpPreviewFrame);

    void updateFrameProps(bool a_forced);

    double valueAtPoint(size_t a_x, size_t a_y, int a_plane);

    void previewValueAtPoint(size_t a_x, size_t a_y, int a_ret[]);

    QImage imageFromRGB(const VSFrame* a_cpFrame);
    struct FrameHolder
    {
        const VSAPI* api;
        const VSFrame* frame;
    };
    static void releaseFrameHolder(void* a_pInfo);

    QImage frameImage(const QRect& a_crop) const;

    void setTitle();

    void saveTimelineBookmarks();
    void loadTimelineBookmarks();

    void saveGeometryDelayed();

    QPoint loadLastScrollBarPositions() const;
    void saveLastScrollBarPositions();

    void setAudioOutput();
    bool openAudioSink(const VSAudioInfo* a_pAudioInfo, int a_outputIndex);
    void stopAudioOutput();
    void playAudioFrame();

    /// Interleaved 16 bit samples for the sink: as many channels as it takes; folded down to stereo when it takes two
    /// and the audio has more.
    QByteArray readAudioFrame(const VSFrame* a_cpFrame, const VSAudioInfo* a_pAudioInfo) const;

    void findAudioWithVideo();
    bool startAudioWithVideo(int a_firstFrame);
    void stopAudioWithVideo();
    double audioWithVideoClock() const;
    int playRequestsInFlightLimit() const;
    void dropStaleFramesForPlay(int a_nextFrame, int a_numFrames);

    Ui::PreviewDialog m_ui;

    PreviewAdvancedSettingsDialog* m_pAdvancedSettingsDialog;

    int64_t m_fpsNum = 0;
    int64_t m_fpsDen = 0;

    int m_frameExpected;
    qlonglong m_frameTimestampExpected;
    int m_frameShown;
    int m_lastFrameRequestedForPlay;
    // frame asked for over IPC while another frame was computed; -1 when none waits
    int m_pendingJumpFrame = -1;
    void applyPendingJump();

    enum class PreviewLoad { Loaded, Deferred, Failed };
    PreviewLoad loadPreview(const QString& a_script, const QString& a_scriptName, const QString& a_previousScript,
                            const QString& a_previousScriptName);
    void runDeferredPreview();
    // the script that waits for the previous one's frame requests, and what was loaded before it
    bool m_deferredPreview = false;
    QString m_deferredScript;
    QString m_deferredScriptName;
    QString m_deferredPreviousScript;
    QString m_deferredPreviousScriptName;
    // frame asked for over IPC while a script waits; shown once it is loaded
    std::optional<int> m_jumpAfterPreview;

    int m_bigFrameStep;

    const VSFrame* m_cpFrame;
    const VSFrame* m_cpPreviewFrame;
    // the frame as pixmap only on demand (snapshot, clipboard): a copy of a 7680x2160 picture per shown frame costs a frame period
    QPixmap m_framePixmap;
    QPixmap framePixmap();
    // the unscaled preview picture, ARGB32 or RGB30 with the 10 bit output
    QImage m_frameImage;
    bool m_highBitDepthOutputActive = false;
    bool m_screenChangeConnected = false;

    bool m_changingCropValues;

    QMenu* m_pPreviewContextMenu;
    QAction* m_pActionFrameToClipboard;
    QAction* m_pActionSaveSnapshot;
    QAction* m_pActionToggleZoomPanel;
    QMenu* m_pMenuZoomModes;
    QActionGroup* m_pActionGroupZoomModes;
    QAction* m_pActionSetZoomModeNoZoom;
    QAction* m_pActionSetZoomModeFixedRatio;
    QAction* m_pActionSetZoomModeFitToFrame;
    QMenu* m_pMenuZoomScaleModes;
    QActionGroup* m_pActionGroupZoomScaleModes;
    QAction* m_pActionSetZoomScaleModeNearest;
    QAction* m_pActionSetZoomScaleModeBilinear;
    QAction* m_pActionToggleCropPanel;
    QAction* m_pActionToggleTimeLinePanel;
    QMenu* m_pMenuTimeLineModes;
    QActionGroup* m_pActionGroupTimeLineModes;
    QAction* m_pActionSetTimeLineModeTime;
    QAction* m_pActionSetTimeLineModeFrames;
    QAction* m_pActionTimeStepForward;
    QAction* m_pActionTimeStepBack;
    QAction* m_pActionPasteCropSnippetIntoScript;
    QAction* m_pActionAdvancedSettingsDialog;
    QAction* m_pActionToggleColorPicker;
    QAction* m_pActionPlay;
    QAction* m_pActionLoadChapters;
    QAction* m_pActionClearBookmarks;
    QAction* m_pActionBookmarkCurrentFrame;
    QAction* m_pActionUnbookmarkCurrentFrame;
    QAction* m_pActionGoToPreviousBookmark;
    QAction* m_pActionGoToNextBookmark;
    QAction* m_pActionPasteShownFrameNumberIntoScript;
    QAction* m_pActionJumpToFrame;
    QAction* m_pActionToggleFramePropsPanel;
    QAction* m_pActionSwitchToOutputIndex0;
    QAction* m_pActionSwitchToOutputIndex1;
    QAction* m_pActionSwitchToOutputIndex2;
    QAction* m_pActionSwitchToOutputIndex3;
    QAction* m_pActionSwitchToOutputIndex4;
    QAction* m_pActionSwitchToOutputIndex5;
    QAction* m_pActionSwitchToOutputIndex6;
    QAction* m_pActionSwitchToOutputIndex7;
    QAction* m_pActionSwitchToOutputIndex8;
    QAction* m_pActionSwitchToOutputIndex9;
    QAction* m_pActionSwitchToOutputIndex10;
    QAction* m_pActionSwitchToOutputIndex11;
    QAction* m_pActionSwitchToOutputIndex12;
    QAction* m_pActionSwitchToOutputIndex13;
    QAction* m_pActionSwitchToOutputIndex14;
    QAction* m_pActionSwitchToOutputIndex15;
    QAction* m_pActionSwitchToOutputIndex16;
    QAction* m_pActionSwitchToOutputIndex17;
    QAction* m_pActionSwitchToOutputIndex18;
    QAction* m_pActionSwitchToOutputIndex19;
    QAction* m_pActionSwitchToPreviousOutputIndex;
    QAction* m_pActionSwitchToNextOutputIndex;

    std::map<QString, ZoomMode> m_actionIDToZoomModeMap;

    std::map<QString, Qt::TransformationMode> m_actionIDToZoomScaleModeMap;

    std::map<QString, TimeLineSlider::DisplayMode> m_actionIDToTimeLineModeMap;

    std::vector<QAction*> m_settableActionsList;

    bool m_playing;
    bool m_processingPlayQueue;
    bool m_nativePlaybackRate;
    double m_secondsBetweenFrames;
    hr_time_point m_lastFrameShowTime;
    QTimer* m_pPlayTimer;
    QIcon m_iconPlay;
    QIcon m_iconPause;

    bool m_alwaysKeepCurrentFrame;

    QTimer* m_pGeometrySaveTimer;
    QByteArray m_windowGeometry;

    qreal m_devicePixelRatio;

    FramePropsPanel* m_pFramePropsPanel;

    bool m_toChangeTitle;
    bool m_scriptTextChanged = false;

    bool m_inPreviewer;

    QMetaObject::Connection m_outputIndexComboBoxConnection;

    bool m_currentIsAudio;
    QAudioSink* m_pAudioSink = nullptr;
    QIODevice* m_pAudioIODevice = nullptr;
    std::map<int, AudioFrame> m_audioCache;
    QTimer* m_pAudioPlayTimer = nullptr;
    double m_audioVolume = 1.0;
    // audio with more than two channels: all of them to the sink, or folded down to stereo (the default)
    bool m_playAllAudioChannels = false;
    // channels the open sink takes (readAudioFrame() writes this many); 0 without a sink
    int m_sinkChannels = 0;
    // sink channel of each source channel when all channels go out in the device's own layout (Windows); empty
    // when the source channels go out in their own order or folded down
    std::vector<int> m_sinkChannelMap;

    // the first audio output of the script, played along with a video output while the Audio button is on
    int m_audioWithVideoIndex = -1;
    VSAudioInfo m_audioWithVideoFormat = {};
    bool m_audioWithVideo = true;
    bool m_audioWithVideoActive = false;
    std::map<int, QByteArray> m_audioWithVideoCache;
    QByteArray m_audioWithVideoPending;  // the part of a frame the sink had no room for yet
    int m_audioWithVideoNextRequest = 0;
    int m_audioWithVideoNextWrite = 0;
    int m_audioWithVideoInFlight = 0;
    int m_audioWithVideoSkipBytes = 0;  // samples of the first audio frame before the first video frame
    int m_audioWithVideoStartFrame = 0;  // the video frame the audio clock starts at
    QTimer* m_pAudioWithVideoTimer = nullptr;
};

class FramePropsPanel : public QTextEdit
{
    Q_OBJECT

  public:
    FramePropsPanel(SettingsManager* a_pSettingsManager, PreviewDialog* a_pFakeParent);

    void setVisible(bool visible) override;

    void keyPressEvent(QKeyEvent* a_pEvent) override;

  public slots:
    void slotHide() { setVisible(false); }

  private:
    PreviewDialog* m_pFakeParent;
    QAction* m_pActionHide;
    int m_widgetWidth = 400;
    int m_widgetHeight = 400;

    void setHideAction(SettingsManager* a_pSettingsManager);
};

#endif  // PREVIEWDIALOG_H_INCLUDED
