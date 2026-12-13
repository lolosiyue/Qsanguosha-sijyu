#include "room-replay-controller.h"

#include "client.h"
#include "clientplayer.h"
#include "dashboard.h"
#include "engine.h"
#include "game-snapshot-service.h"
#include "game-snapshot.h"
#include "mainwindow.h"
#include "qsanbutton.h"
#include "recorder.h"
#include "replay-diagnostic-exporter.h"
#include "replay-index.h"
#include "replay-timeline.h"
#include "room.h"
#include "roomscene.h"
#include "runtime-paths.h"
#include "server-core.h"
#include "settings.h"
#include "theme-pack.h"
#ifdef QSAN_XP_LEGACY
#include "local-server-controller.h"
#endif

#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QDebug>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGraphicsProxyWidget>
#include <QHostAddress>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QPalette>
#include <QPushButton>
#include <QSet>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

QRectF ReplayerControlBar::boundingRect() const
{
	// Four skin buttons, two 52px text actions and the same 49px allowance
	// the original control bar reserved after its time-label origin.
	return QRectF(0, 0,
		(S_BUTTON_WIDTH + S_BUTTON_GAP) * 4 + (52 + S_BUTTON_GAP) * 2 + 49,
		S_BUTTON_HEIGHT * (perspective_box ? 2 : 1) + (perspective_box ? S_BUTTON_GAP : 0));
}

void ReplayerControlBar::paint(QPainter*,const QStyleOptionGraphicsItem*,QWidget*)
{
}

ReplayerControlBar::ReplayerControlBar(Dashboard*dashboard)
	: time_label(nullptr), takeover_button(nullptr), export_button(nullptr), perspective_box(nullptr),
	  speed(1.0), export_in_progress(false)
{
	QSanButton*play,*uniform,*slow_down,*speed_up;

	uniform = new QSanButton("replay","uniform",this);
	slow_down = new QSanButton("replay","slow-down",this);
	play = new QSanButton("replay","pause",this);
	speed_up = new QSanButton("replay","speed-up",this);
	play->setStyle(QSanButton::S_STYLE_TOGGLE);
	uniform->setStyle(QSanButton::S_STYLE_TOGGLE);

	int step = S_BUTTON_GAP+S_BUTTON_WIDTH;
	uniform->setPos(0,0);
	slow_down->setPos(step,0);
	play->setPos(step*2,0);
	speed_up->setPos(step*3,0);

	// This is a normal widget instead of a skin button because takeover is a
	// new action and old skin packs do not contain a replay/takeover sprite.
	takeover_button = new QPushButton(tr("Take over"));
	takeover_button->setFixedSize(52, S_BUTTON_HEIGHT);
	QGraphicsProxyWidget *takeoverWidget = new QGraphicsProxyWidget(this);
	takeoverWidget->setWidget(takeover_button);
	takeoverWidget->setPos(step*4, 0);
	connect(takeover_button, &QPushButton::clicked,
		this, &ReplayerControlBar::requestTakeover);

	export_button = new QPushButton(tr("Export"));
	export_button->setToolTip(tr("Export bug diagnostic bundle"));
	export_button->setFixedSize(52, S_BUTTON_HEIGHT);
	QGraphicsProxyWidget *exportWidget = new QGraphicsProxyWidget(this);
	exportWidget->setWidget(export_button);
	exportWidget->setPos(step*4 + 52 + S_BUTTON_GAP, 0);
	connect(export_button, &QPushButton::clicked,
		this, &ReplayerControlBar::exportRequested);

	time_label = new QLabel;
	time_label->setAttribute(Qt::WA_NoSystemBackground);
	time_label->setText("-----------------------------------------------------");
	QPalette palette;
	palette.setColor(QPalette::WindowText,ThemePacks::color(QStringLiteral("table-text"), UiConfig.TextEditColor));
	time_label->setPalette(palette);

	QGraphicsProxyWidget*widget = new QGraphicsProxyWidget(this);
	widget->setWidget(time_label);
	widget->setPos(step*4 + (52 + S_BUTTON_GAP)*2, 0);

	Replayer*replayer = ClientInstance->getReplayer();
	if (!replayer->perspectives().isEmpty()) {
		QLabel *label = new QLabel(tr("Perspective"));
		QGraphicsProxyWidget *labelWidget = new QGraphicsProxyWidget(this);
		labelWidget->setWidget(label);
		labelWidget->setPos(0, S_BUTTON_HEIGHT + S_BUTTON_GAP);
		perspective_box = new QComboBox;
		perspective_box->setObjectName(QStringLiteral("replayPerspective"));
		perspective_box->setToolTip(tr("Recorded seat perspective"));
		perspective_box->setFixedSize(190, S_BUTTON_HEIGHT);
		for (const Replayer::Perspective &seat : replayer->perspectives()) {
			perspective_box->addItem(QStringLiteral("%1 (%2)").arg(
				seat.screenName.isEmpty() ? seat.playerName : seat.screenName, seat.playerName), seat.playerName);
			if (seat.playerName == replayer->sourcePlayerName())
				perspective_box->setCurrentIndex(perspective_box->count() - 1);
		}
		QGraphicsProxyWidget *selector = new QGraphicsProxyWidget(this);
		selector->setWidget(perspective_box);
		selector->setPos(80, S_BUTTON_HEIGHT + S_BUTTON_GAP);
		connect(perspective_box, QOverload<int>::of(&QComboBox::activated), this, [this](int) {
			emit perspectiveRequested(perspective_box->currentData().toString());
		});
		connect(ClientInstance, &Client::gamePresentationStateChanged,
			this, &ReplayerControlBar::updatePerspectiveAvailability);
		updatePerspectiveAvailability();
	}
	connect(play,SIGNAL(clicked()),replayer,SLOT(toggle()));
	connect(uniform,SIGNAL(clicked()),replayer,SLOT(uniform()));
	connect(slow_down,SIGNAL(clicked()),replayer,SLOT(slowDown()));
	connect(speed_up,SIGNAL(clicked()),replayer,SLOT(speedUp()));
	connect(replayer, &Replayer::elasped, this, &ReplayerControlBar::setTime,
		Qt::QueuedConnection);
	connect(replayer,SIGNAL(speed_changed(qreal)),this,SLOT(setSpeed(qreal)));
	play->setState(replayer->isPlaying() ? QSanButton::S_STATE_UP : QSanButton::S_STATE_DOWN);

	speed = replayer->getSpeed();
	setParentItem(dashboard);
	setPos(S_BUTTON_GAP,-S_BUTTON_GAP-boundingRect().height());

	duration_str = FormatTime(replayer->getDuration());
	updateTakeoverAvailability();
	connect(replayer, &Replayer::seek_finished,
		this, &ReplayerControlBar::updateTakeoverAvailability);
	connect(replayer, &Replayer::node_reached,
		this, [this](int) { updateTakeoverAvailability(); });
}

void ReplayerControlBar::updatePerspectiveAvailability()
{
	Replayer *replayer = ClientInstance ? ClientInstance->getReplayer() : nullptr;
	if (!perspective_box || !replayer) return;
	QStandardItemModel *model = qobject_cast<QStandardItemModel *>(perspective_box->model());
	if (!model) return;
	const auto &seats = replayer->perspectives();
	for (int i = 0; i < seats.size(); ++i) {
		if (QStandardItem *item = model->item(i)) {
			const bool available = seats.at(i).availableFromMs <= ClientInstance->lastReplayElapsedMs()
				&& ClientInstance->getPlayer(seats.at(i).playerName);
			item->setEnabled(available);
			item->setToolTip(available ? QString() : tr("This seat has not joined yet"));
		}
	}
}

void ReplayerControlBar::updateTakeoverAvailability()
{
	Replayer *replayer = ClientInstance ? ClientInstance->getReplayer() : nullptr;
	if (takeover_button) {
		takeover_button->setEnabled(!export_in_progress && replayer
			&& replayer->getNearestTakeoverNodeAtOrBeforeCurrent() >= 0);
	}
	if (export_button) {
		export_button->setEnabled(!export_in_progress && replayer
			&& replayer->isValid()
			&& replayer->getPath().endsWith(QStringLiteral(".txt"), Qt::CaseInsensitive)
			&& replayer->hasTakeoverSnapshots());
	}
}

void ReplayerControlBar::setExportInProgress(bool inProgress)
{
	export_in_progress = inProgress;
	updateTakeoverAvailability();
}

void ReplayerControlBar::requestTakeover()
{
	Replayer *replayer = ClientInstance ? ClientInstance->getReplayer() : nullptr;
	if (!replayer)
		return;

	const int nodeIndex = replayer->getNearestTakeoverNodeAtOrBeforeCurrent();
	if (nodeIndex < 0)
		return;
	// Opening the replay only hashes its snapshot files, so a damaged one shows up here.
	auto snapshot = replayer->getSnapshot(nodeIndex);
	if (!snapshot) {
		QMessageBox::warning(QApplication::activeWindow(), tr("Take over"),
			tr("This turn's takeover snapshot could not be loaded."));
		return;
	}

	const GlobalSnapshot state = snapshot->getState();
	QList<int> aliveRows;
	QDialog dialog(QApplication::activeWindow());
	dialog.setWindowTitle(tr("Take over a seat"));
	QVBoxLayout *layout = new QVBoxLayout(&dialog);
	layout->addWidget(new QLabel(tr("Select a seat to take over:"), &dialog));
	QComboBox *seatBox = new QComboBox(&dialog);

	int preferredRow = -1;
	QString preferredSeat = Self ? Self->objectName() : QString();
	bool preferredAlive = false;
	for (const PlayerSnapshot &player : state.players) {
		if (player.objectName == preferredSeat && player.alive)
			preferredAlive = true;
	}
	if (!preferredAlive)
		preferredSeat = state.currentPlayer;

	for (const PlayerSnapshot &player : state.players) {
		const QString label = player.screenName.isEmpty()
			? player.objectName
			: QStringLiteral("%1 (%2)").arg(player.screenName, player.objectName);
		seatBox->addItem(label, player.objectName);
		const int row = seatBox->count() - 1;
		if (player.alive)
			aliveRows << row;
		else if (QStandardItemModel *model = qobject_cast<QStandardItemModel *>(seatBox->model()))
			if (QStandardItem *item = model->item(row))
				item->setEnabled(false);
		if (player.objectName == preferredSeat && player.alive)
			preferredRow = row;
	}
	if (preferredRow >= 0)
		seatBox->setCurrentIndex(preferredRow);
	else if (!aliveRows.isEmpty())
		seatBox->setCurrentIndex(aliveRows.first());
	else
		return;
	layout->addWidget(seatBox);

	QDialogButtonBox *buttons = new QDialogButtonBox(
		QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
	layout->addWidget(buttons);
	connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	if (dialog.exec() != QDialog::Accepted)
		return;

	const QString seatName = seatBox->currentData().toString();
	if (seatName.isEmpty() || !aliveRows.contains(seatBox->currentIndex()))
		return;

	QString actor = state.currentPlayer;
	for (const PlayerSnapshot &player : state.players) {
		if (player.objectName == state.currentPlayer) {
			actor = player.screenName.isEmpty() ? player.objectName : player.screenName;
			break;
		}
	}
	const QString prompt = tr("Take over from turn %1 (%2's turn)?")
		.arg(QString::number(snapshot->getTurnSerial()), actor);
	if (QMessageBox::question(QApplication::activeWindow(), tr("Take over"), prompt,
		QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
		return;

	emit takeoverRequested(replayer->getTakeoverSnapshotPath(nodeIndex), seatName);
}

QString ReplayerControlBar::FormatTime(int secs)
{
	int minutes = secs/60;
	int remainder = secs % 60;
	return QString("%1:%2").arg(minutes,2,10,QChar('0')).arg(remainder,2,10,QChar('0'));
}

void ReplayerControlBar::setSpeed(qreal speed)
{
	this->speed = speed;
}

void ReplayerControlBar::setTime(int secs)
{
	time_label->setText(QString("<b>x%1 </b> [%2/%3]").arg(speed).arg(FormatTime(secs)).arg(duration_str));
	updateTakeoverAvailability();
}

RoomReplayController::RoomReplayController(RoomScene *scene, QMainWindow *mainWindow)
	: QObject(scene), m_scene(scene), m_mainWindow(mainWindow),
	  m_replayControl(nullptr), m_replayTimeline(nullptr)
{
#ifdef QSAN_XP_LEGACY
	MainWindow *ownerWindow = qobject_cast<MainWindow *>(m_mainWindow);
	LocalServerController *owner = ownerWindow ? ownerWindow->localServerController() : nullptr;
	if (owner && owner->isReady() && !owner->hostOnly()
		&& Config.HostAddress == owner->endpoint() && !ClientInstance->getReplayer()) {
		m_xpReplayGeneration = owner->generation();
		connect(owner, &LocalServerController::replayFinalized, this,
			[this, owner](const QString &path, bool ok, const QString &detail) {
				if (owner->generation() != m_xpReplayGeneration || !m_xpReplayExports.contains(path)) return;
				const bool reportFailure = m_xpReplayExports.take(path);
				if (ok) qInfo().noquote() << "Replay snapshot manifest saved:" << path;
				else {
					qWarning().noquote() << "Replay snapshot manifest was not saved:" << detail;
					if (reportFailure && detail != QStringLiteral("cancelled"))
						QMessageBox::warning(m_mainWindow, tr("Save replay record"),
							tr("The replay was saved, but its takeover snapshots could not be saved: %1").arg(detail));
				}
			});
	}
#endif
}

RoomReplayController::~RoomReplayController()
{
	if (m_pendingReplayCaptureId != 0 && ClientInstance
		&& ClientInstance->getReplayer()) {
		ClientInstance->getReplayer()->cancelStateCaptureBoundary(
			m_pendingReplayCaptureId);
	}
	if (m_replayExportInProgress && QApplication::overrideCursor())
		QApplication::restoreOverrideCursor();
}

void RoomReplayController::createPlaybackUi(Dashboard *dashboard)
{
	createReplayControlBar(dashboard);
	createReplayTimeline();
}

void RoomReplayController::createReplayControlBar(Dashboard *dashboard)
{
	m_replayControl = new ReplayerControlBar(dashboard);
	connect(m_replayControl, &ReplayerControlBar::takeoverRequested,
		this, &RoomReplayController::takeoverRequested);
	connect(m_replayControl, &ReplayerControlBar::exportRequested,
		this, &RoomReplayController::exportReplayDiagnosticBundle);
	connect(m_replayControl, &ReplayerControlBar::perspectiveRequested,
		this, &RoomReplayController::perspectiveRequested);
	connect(ClientInstance, &Client::replayStateCaptureReady,
		this, &RoomReplayController::onReplayStateCaptureReady);
	Replayer *replayer = ClientInstance->getReplayer();
	connect(replayer, &QThread::finished, this, [this]() {
		if (!m_replayExportInProgress || m_pendingReplayCaptureId == 0)
			return;
		finishReplayDiagnosticExport(QJsonObject(), false,
			tr("Replay has finished; an event barrier cannot be created"));
	});
}

void RoomReplayController::setReplayExportInProgress(bool inProgress)
{
	m_replayExportInProgress = inProgress;
	if (m_replayControl) {
		m_replayControl->setEnabled(!inProgress);
		m_replayControl->setExportInProgress(inProgress);
	}
	if (m_replayTimeline)
		m_replayTimeline->setEnabled(!inProgress);
}

void RoomReplayController::exportReplayDiagnosticBundle()
{
	if (m_replayExportInProgress || !ClientInstance)
		return;

	Replayer *replayer = ClientInstance->getReplayer();
	if (!replayer || !replayer->isValid()
		|| !replayer->getPath().endsWith(QStringLiteral(".txt"), Qt::CaseInsensitive)
		|| !replayer->hasTakeoverSnapshots())
		return;

	const QFileInfo replayInfo(replayer->getPath());
	const QString timestamp = QDateTime::currentDateTimeUtc().toString(
		QStringLiteral("yyyyMMdd'T'HHmmss'Z'"));
	const QString defaultName = QStringLiteral("%1-bug-%2.qsgbug.zip")
		.arg(replayInfo.completeBaseName(), timestamp);
	QString outputPath = QFileDialog::getSaveFileName(m_mainWindow,
		tr("Export bug diagnostic bundle"),
		QDir(replayInfo.absolutePath()).filePath(defaultName),
		tr("QSanguosha bug diagnostic bundle (*.qsgbug.zip)"));
	if (outputPath.isEmpty())
		return;
	if (outputPath.endsWith(QStringLiteral(".qsgbug.zip"), Qt::CaseInsensitive)) {
		// Keep the canonical extension selected by the dialog.
	} else if (outputPath.endsWith(QStringLiteral(".qsgbug"), Qt::CaseInsensitive))
		outputPath += QStringLiteral(".zip");
	else if (outputPath.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive)) {
		outputPath.chop(4);
		outputPath += QStringLiteral(".qsgbug.zip");
	} else {
		outputPath += QStringLiteral(".qsgbug.zip");
	}

	m_pendingReplayBundlePath = outputPath;
	setReplayExportInProgress(true);
	QApplication::setOverrideCursor(Qt::WaitCursor);

	const quint64 requestId = replayer->requestStateCaptureBoundary();
	if (requestId == 0) {
		finishReplayDiagnosticExport(QJsonObject(), false,
			tr("Replay has ended or the event barrier cannot be created"));
		return;
	}
	m_pendingReplayCaptureId = requestId;

	QTimer::singleShot(2000, this, [this, requestId]() {
		if (!m_replayExportInProgress
			|| m_pendingReplayCaptureId != requestId)
			return;
		finishReplayDiagnosticExport(QJsonObject(), false,
			tr("Timed out after 2 seconds waiting for an exact event barrier"));
	});
}

void RoomReplayController::onReplayStateCaptureReady(quint64 requestId,
	const QJsonObject &clientCore, int lastAppliedPairIndex, qint64 elapsedMs)
{
	if (!m_replayExportInProgress
		|| requestId != m_pendingReplayCaptureId) {
		Replayer *replayer = ClientInstance ? ClientInstance->getReplayer() : nullptr;
		if (replayer)
			replayer->releaseStateCaptureBoundary(requestId);
		return;
	}

	QJsonObject stateNow{
		{QStringLiteral("schemaVersion"), 1},
		{QStringLiteral("restorable"), false},
		{QStringLiteral("alignment"), lastAppliedPairIndex < 0
			? QStringLiteral("before-first-event")
			: QStringLiteral("after-event")},
		{QStringLiteral("lastAppliedPairIndex"), lastAppliedPairIndex},
		{QStringLiteral("elapsedMs"), elapsedMs},
		{QStringLiteral("clientCore"), clientCore}
	};
	finishReplayDiagnosticExport(stateNow, true, QString());
}

void RoomReplayController::finishReplayDiagnosticExport(const QJsonObject &stateNow,
	bool includeStateNow, const QString &stateNowOmission)
{
	Replayer *replayer = ClientInstance ? ClientInstance->getReplayer() : nullptr;
	ReplayDiagnosticExportResult result;
	if (!replayer) {
		result.error = tr("Replay has been closed");
	} else {
		ReplayDiagnosticExportRequest request;
		request.replayPath = replayer->getPath();
		request.manifestPath = replayer->getTakeoverManifestPath();
		request.snapshotPaths = replayer->getTakeoverSnapshotPaths();
		// Each snapshot keeps its resolution history in content-addressed page
		// files; consecutive snapshots share most of them.
		const QString historyDir = QDir(GameSnapshot::getSnapshotDir(request.replayPath))
			.filePath(QStringLiteral("history"));
		QSet<QString> chunkNames;
		QString chunkError;
		for (const QString &snapshotPath : request.snapshotPaths) {
			QStringList names;
			if (!GameSnapshot::readHistoryChunkNames(snapshotPath, &names, &chunkError))
				break;
			for (const QString &name : names) {
				if (chunkNames.contains(name))
					continue;
				chunkNames.insert(name);
				request.historyChunkPaths << QDir(historyDir).filePath(name);
			}
		}
		request.includeStateNow = includeStateNow;
		request.stateNow = stateNow;
		request.stateNowOmission = stateNowOmission;
		request.includeDiagnostics = true;
		request.diagnostics = ReplayDiagnosticExporter::createDiagnostics(*replayer);
		if (chunkError.isEmpty()) {
			result = ReplayDiagnosticExporter::exportBundle(
				m_pendingReplayBundlePath, request);
		} else {
			result.error = chunkError;
		}
	}

	const quint64 requestId = m_pendingReplayCaptureId;
	if (requestId != 0 && replayer) {
		if (includeStateNow)
			replayer->releaseStateCaptureBoundary(requestId);
		else
			replayer->cancelStateCaptureBoundary(requestId);
	}
	m_pendingReplayCaptureId = 0;
	setReplayExportInProgress(false);
	if (QApplication::overrideCursor())
		QApplication::restoreOverrideCursor();

	const QString outputPath = m_pendingReplayBundlePath;
	m_pendingReplayBundlePath.clear();
	if (!result.success) {
		QMessageBox::critical(m_mainWindow, tr("Export failed"),
			result.error.isEmpty() ? tr("Unable to create diagnostic bundle") : result.error);
		return;
	}

	QString stateStatus = tr("Included");
	if (result.omittedFiles.contains(QStringLiteral("state-now.json"))) {
		stateStatus = tr("Omitted: %1").arg(
			result.omittedFiles.value(QStringLiteral("state-now.json")));
	}
	QString diagnosticsStatus = tr("Included");
	if (result.omittedFiles.contains(QStringLiteral("diagnostics.json"))) {
		diagnosticsStatus = tr("Omitted: %1").arg(
			result.omittedFiles.value(QStringLiteral("diagnostics.json")));
	}

	QMessageBox::information(m_mainWindow, tr("Export complete"),
		tr("Diagnostic bundle: %1\nstate-now.json: %2\ndiagnostics.json: %3\n\nReplay snapshots may contain local paths. Replay and state-now may also contain player names, chat, room or connection metadata.")
			.arg(QDir::toNativeSeparators(outputPath), stateStatus,
				diagnosticsStatus));
}

void RoomReplayController::createReplayTimeline()
{
	if (!ClientInstance->getReplayer())
		return;

	m_replayTimeline = new ReplayTimeline();
	m_scene->addItem(m_replayTimeline);

	ReplayIndex *index = ClientInstance->getReplayer()->getIndex();
	if (index) {
		m_replayTimeline->setIndex(index);
	}
	m_replayTimeline->setDuration(ClientInstance->getReplayer()->getDuration());

	connect(m_replayTimeline, &ReplayTimeline::timeChanged, this, &RoomReplayController::onReplayTimelineTimeChanged);
	connect(m_replayTimeline, &ReplayTimeline::nodeClicked, this, &RoomReplayController::onReplayTimelineNodeClicked);
	connect(ClientInstance->getReplayer(), &Replayer::elasped,
		this, &RoomReplayController::updateReplayTimeline, Qt::QueuedConnection);

	m_replayTimeline->setPos(100, m_scene->sceneRect().height() - 50);
}

void RoomReplayController::updateReplayTimeline(int secs)
{
	if (m_replayTimeline) {
		m_replayTimeline->setCurrentTime(secs);
	}
}

void RoomReplayController::onReplayTimelineTimeChanged(int secs)
{
	if (ClientInstance->getReplayer()) {
		ClientInstance->getReplayer()->jumpToElapsed(secs * 1000);
	}
}

void RoomReplayController::onReplayTimelineNodeClicked(int nodeIndex)
{
	if (ClientInstance->getReplayer()) {
		ClientInstance->getReplayer()->jumpToNode(nodeIndex);
	}
}

void RoomReplayController::saveReplayRecord()
{
	QString filename = QFileDialog::getSaveFileName(m_mainWindow,tr("Save replay record"),
		QStandardPaths::writableLocation(QStandardPaths::HomeLocation),
		tr("Pure text replay file (*.txt);;Image replay file (*.png)"));

	if (filename.isEmpty()) return;
#ifdef QSAN_XP_LEGACY
	if (m_xpReplayExports.contains(QFileInfo(filename).absoluteFilePath())) return;
#endif
	if (!ClientInstance->save(filename))
		return;

#ifdef QSAN_XP_LEGACY
	if (localReplayController() && !filename.endsWith(QStringLiteral(".png"), Qt::CaseInsensitive)) {
		finalizeLocalReplay(filename, true);
		return;
	}
#endif

	const auto session = localReplaySession();
	if (session && session->publishedSnapshotCount() > 0
		&& !filename.endsWith(QStringLiteral(".png"), Qt::CaseInsensitive)) {
		QString error;
		if (!session->finalizeManifest(filename, &error))
			qWarning().noquote() << "Replay snapshot manifest was not saved:" << error;
	}
}

QSharedPointer<const GameSnapshotService> RoomReplayController::localReplaySession() const
{
	MainWindow *window = qobject_cast<MainWindow *>(m_mainWindow);
	Server *server = window ? window->localGameServer() : nullptr;
	if (!Self || !server)
		return QSharedPointer<const GameSnapshotService>();

	// Player ids are only unique within one server. If a local server is running but
	// this client joined a remote one, a remote player could share an id with a local
	// player and would pick up an unrelated session, so only a local connection counts.
	QString host = Config.HostAddress.trimmed();
	if (host.startsWith(QLatin1Char('['))) {
		host = host.mid(1, host.indexOf(QLatin1Char(']')) - 1);
	} else if (host.count(QLatin1Char(':')) == 1) {
		host = host.left(host.indexOf(QLatin1Char(':')));
	}
	if (host.compare(QStringLiteral("localhost"), Qt::CaseInsensitive) != 0
		&& !QHostAddress(host).isLoopback())
		return QSharedPointer<const GameSnapshotService>();

	return server->replaySessionForPlayer(Self->objectName());
}

void RoomReplayController::recorderAutoSave()
{
	if(ClientInstance->getReplayer()||!Config.value("recorder/autosave",true).toBool())
		return;

	const auto session = localReplaySession();
	bool takeoverSession = session && session->isTakeoverSession();
#ifdef QSAN_XP_LEGACY
	LocalServerController *owner = localReplayController();
	if (owner) takeoverSession = owner->takeoverSession();
#endif
	const bool localRecording = session && session->publishedSnapshotCount() > 0;
	// When the local server already wrote takeover snapshots for this game, the replay
	// and its manifest must be saved together even with networkonly set. Snapshots
	// without the matching replay and manifest can never be loaded, and would only
	// be deleted again when the session is released.
	if(Config.value("recorder/networkonly",true).toBool() && !takeoverSession && !localRecording){
		bool is_network = false;
		foreach(const ClientPlayer*player,ClientInstance->getPlayers()){
			is_network = player!=Self&&player->getState()!="robot";
			if(is_network) break;
		}
		if(!is_network)
			return;
	}

	QString filename;
	if (session && !session->getReplayPath().isEmpty())
		filename = session->getReplayPath();
	else {
#ifdef QSAN_XP_LEGACY
		// Stable ASCII paths also keep the XP snapshot sidecar portable across locales.
		filename = QSanRuntimePaths::recordDir()+"/"+QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz")+".txt";
#else
		filename = QSanRuntimePaths::recordDir()+"/"+QDateTime::currentDateTime().toString("yyyy年MM月dd日HH时mm分ss秒")+".txt";
#endif
	}
#ifdef QSAN_XP_LEGACY
	if (m_xpReplayExports.contains(QFileInfo(filename).absoluteFilePath())) return;
#endif
	if (!ClientInstance->save(filename))
		return;

#ifdef QSAN_XP_LEGACY
	if (owner) {
		finalizeLocalReplay(filename, false);
		return;
	}
#endif

	if (localRecording) {
		QString error;
		if (!session->finalizeManifest(filename, &error))
			qWarning().noquote() << "Replay snapshot manifest was not saved:" << error;
	}
}

#ifdef QSAN_XP_LEGACY
LocalServerController *RoomReplayController::localReplayController() const
{
	MainWindow *window = qobject_cast<MainWindow *>(m_mainWindow);
	LocalServerController *owner = window ? window->localServerController() : nullptr;
	return owner && owner->active() && !owner->hostOnly() && !m_xpReplayGeneration.isEmpty()
		&& owner->generation() == m_xpReplayGeneration ? owner : nullptr;
}

void RoomReplayController::finalizeLocalReplay(const QString &filename, bool reportFailure)
{
	LocalServerController *owner = localReplayController();
	const QString path = QFileInfo(filename).absoluteFilePath();
	m_xpReplayExports.insert(path, reportFailure);
	// Only the owned helper can access this game's authoritative snapshots.
	if (!owner || !Self || owner->finalizeReplay(path, Self->objectName()).isEmpty()) {
		m_xpReplayExports.remove(path);
		qWarning().noquote() << "Replay snapshot export could not be queued:" << path;
		if (reportFailure)
			QMessageBox::warning(m_mainWindow, tr("Save replay record"), tr("The local server is not ready to save takeover snapshots."));
	}
}
#endif
