#include "mainWindow.h"

const QString MainWindow::kLegacyExtensionSettingsKey = QString("extention");

MainWindow::MainWindow(QWidget* parent):QMainWindow(parent) {

        setWindowTitle(QString("mzWatcher (%1)").arg(MAVEN_VERSION));

        //initialize
        timerId=0;


        readSettings();

	extension = settings->value("extension").toString().remove(QRegularExpression("^\\."));
	sourceFolder = settings->value("sourceFolder").toString();
	destFolder   = settings->value("destFolder").toString();
	convertCommand = settings->value("convertCommand").toString();
	maxDayDiff=settings->value("maxDayDiff").toInt();

	warningComputerName = settings->value("warningComputerName").toString();
	if (warningComputerNameWasUnset) {
	    // First time this setting has ever existed -- pre-fill the widget
	    // (not the persisted default, which stays empty) with a sensible
	    // guess. The user may still clear it; once writeSettings() runs
	    // once, "contains" will be true forever after, so this only ever
	    // fires on a brand-new settings file.
	    warningComputerName = QSysInfo::machineHostName();
	}
	warningEmailAddresses = settings->value("warningEmailAddresses").toString();
	mailerConfigFile = settings->value("mailerConfigFile").toString();

	centralWidget = new QWidget(parent);
	guiForm = new Ui_mzWatcherGui();
	guiForm->setupUi(centralWidget);
	setCentralWidget(centralWidget);
	centralWidget->setVisible(true);

	guiForm->sourceFolderEdit->setText(sourceFolder);
	guiForm->destFolderEdit->setText(destFolder);
	guiForm->commandEdit->setText(convertCommand);
        guiForm->extensionEdit->setText(extension);
        guiForm->progressBar->hide();
        guiForm->monitorTimeout->setValue(settings->value("monitorTimeout").toInt());
        guiForm->converter_waitTime->setValue(settings->value("converter_waitTime", 5).toInt());
        guiForm->minimumsFileSize->setValue(settings->value("minimumsFileSize", 10).toInt());
        guiForm->destFileFormatBox->setCurrentText(settings->value("destFileFormat").toString());
        guiForm->makeCopyCheckBox->setChecked(settings->value("makeCopyChecked").toBool());
        guiForm->processingThreadsSpinBox->setValue(settings->value("processingThreads", 10).toInt());
        guiForm->dayDiffBox->setValue(maxDayDiff);
        guiForm->settingsLocationEdit->setText("\"" + settings->fileName() + "\"");

        guiForm->automaticWarningsCheckBox->setChecked(settings->value("automaticWarningsEnabled").toBool());
        guiForm->warningComputerNameEdit->setText(warningComputerName);
        guiForm->warningEmailAddressesEdit->setText(warningEmailAddresses);
        guiForm->mailerConfigFileEdit->setText(mailerConfigFile);

        {
            int ruleCount = settings->beginReadArray("warningSizeRules");
            for (int i = 0; i < ruleCount; ++i) {
                settings->setArrayIndex(i);
                QString regex = settings->value("regex").toString();
                int threshold = settings->value("threshold", 70).toInt();
                QString unit = settings->value("unit", "kB").toString();
                addWarningSizeRule(regex, threshold, unit);
            }
            settings->endArray();
        }

        // Trailing stretch keeps rows packed at the top, equally spaced at
        // their natural height, instead of stretching to fill the tab --
        // addGcsSyncTarget() always inserts new rows just before this.
        guiForm->gcsSyncTargetsContainerLayout->addStretch(1);
        guiForm->otherSyncTargetsContainerLayout->addStretch(1);

        {
            int targetCount = settings->beginReadArray("gcsSyncTargets");
            for (int i = 0; i < targetCount; ++i) {
                settings->setArrayIndex(i);
                QString bucket = settings->value("bucket").toString();
                QString keyFile = settings->value("keyFile").toString();
                QString additionalFiles = settings->value("additionalFiles").toString();
                addGcsSyncTarget(bucket, keyFile, additionalFiles);
            }
            settings->endArray();

            // One-time migration: carry forward the old single gcs_key_file/
            // target_bucket pair (from before multiple sync targets existed)
            // as the first row, rather than silently dropping an
            // already-configured sync setup -- same spirit as the
            // extension/convertCommand migrations in readSettings().
            if (targetCount == 0) {
                QString legacyKeyFile = settings->value("gcs_key_file").toString();
                QString legacyBucket = settings->value("target_bucket").toString();
                if (!legacyKeyFile.isEmpty() || !legacyBucket.isEmpty()) {
                    addGcsSyncTarget(legacyBucket, legacyKeyFile);
                }
            }
        }

        {
            int otherTargetCount = settings->beginReadArray("otherSyncTargets");
            for (int i = 0; i < otherTargetCount; ++i) {
                settings->setArrayIndex(i);
                QString bucket = settings->value("bucket").toString();
                QString keyFile = settings->value("keyFile").toString();
                QString localFilePath = settings->value("localFilePath").toString();
                QString nameRegex = settings->value("nameRegex").toString();
                bool watching = settings->value("watching").toBool();
                addOtherSyncTarget(bucket, keyFile, localFilePath, nameRegex, watching);
            }
            settings->endArray();
        }

        guiForm->watchButton->setCheckable(true);
        guiForm->watchButton->setChecked(settings->value("watchButtonState").toBool());


        connect(guiForm->refreshButton,SIGNAL(pressed()),this,SLOT(updateFileList()));
        connect(guiForm->convertButton,SIGNAL(pressed()),this,SLOT(processSelectedFiles()));
        connect(guiForm->watchButton,SIGNAL(toggled(bool)),this,SLOT(monitor()));

        connect(guiForm->sourceFolderEdit,SIGNAL(textEdited(QString)),this,SLOT(getFormValues()));
        connect(guiForm->destFolderEdit,SIGNAL(textEdited(QString)),this,SLOT(getFormValues()));
        connect(guiForm->commandEdit,SIGNAL(textEdited(QString)),this,SLOT(getFormValues()));
	connect(guiForm->extensionEdit,SIGNAL(textEdited(QString)),this,SLOT(getFormValues()));
	connect(guiForm->dayDiffBox,SIGNAL(valueChanged(int)),this,SLOT(getFormValues()));
	connect(guiForm->destFolderButton,SIGNAL(pressed()),this,SLOT(selectDestFolder()));
	connect(guiForm->sourceFolderButton,SIGNAL(pressed()),this,SLOT(selectSourceFolder()));
        connect(guiForm->clearDatabaseButton,SIGNAL(pressed()),this,SLOT(clearTables()));
        connect(guiForm->clearLogButton,SIGNAL(pressed()),this,SLOT(clearLog()));
        connect(guiForm->addGcsSyncTargetButton,SIGNAL(pressed()),this,SLOT(addGcsSyncTargetClicked()));

        guiForm->stopAllButton->setIcon(style()->standardIcon(QStyle::SP_BrowserStop));
        connect(guiForm->stopAllButton,SIGNAL(pressed()),this,SLOT(stopAllJobs()));

        QTimer *scheduledActionsTimer = new QTimer(this);
        connect(scheduledActionsTimer, &QTimer::timeout, this, &MainWindow::tickScheduledActionsCountdown);
        scheduledActionsTimer->start(1000);
        connect(guiForm->addOtherSyncTargetButton,SIGNAL(pressed()),this,SLOT(addOtherSyncTargetClicked()));

        connect(guiForm->automaticWarningsCheckBox,SIGNAL(toggled(bool)),this,SLOT(getFormValues()));
        connect(guiForm->warningComputerNameEdit,SIGNAL(textEdited(QString)),this,SLOT(getFormValues()));
        connect(guiForm->warningEmailAddressesEdit,SIGNAL(textEdited(QString)),this,SLOT(getFormValues()));
        connect(guiForm->addWarningSizeRuleButton,SIGNAL(pressed()),this,SLOT(addWarningSizeRuleClicked()));
        connect(guiForm->mailerConfigFileButton,SIGNAL(pressed()),this,SLOT(selectMailerConfigFile()));
        connect(guiForm->mailerConfigFileEdit,SIGNAL(textEdited(QString)),this,SLOT(getFormValues()));

	commandQueue = new QThreadPool(this);
	commandQueue->setMaxThreadCount(guiForm->processingThreadsSpinBox->value());
	connect(guiForm->processingThreadsSpinBox, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int value) {
		commandQueue->setMaxThreadCount(value);
	});

	updateMailerConfigStatus();


        QString dbDir = QStandardPaths::writableLocation(QStandardPaths::DataLocation);
        QString dbname = dbDir + "/mzWatcher.db";

        // QSqlDatabase/SQLite will not create a missing parent directory on
        // its own -- DB.open() fails silently if dbDir doesn't exist yet
        // (e.g. the first run after an applicationName/organizationName
        // change moves this path), and every later query then fails with a
        // generic "Unable to fetch row" rather than a specific error, since
        // there's no open connection to even check the schema against.
        QDir().mkpath(dbDir);

        logFile.setFileName(dbDir + "/mzWatcher.log");
        logFile.open(QIODevice::Append | QIODevice::Text);
        guiForm->clearLogButton->setToolTip(logFile.fileName());

        setStatus("Using Database: \"" + dbname + "\"");
        guiForm->clearDatabaseButton->setToolTip(dbname);
        DB = QSqlDatabase::addDatabase("QSQLITE", dbname);
        DB.setDatabaseName(dbname);
        if (! DB.open()) {
            setStatus("Failed to open database \"" + dbname + "\": " + DB.lastError().text());
        }
        createTables();
       //clearTables();

       /*
	DB = QSqlDatabase::addDatabase("QODBC");
	DB.setDatabaseName("MetabolomicsDB");

	if (DB.open()) {
		setStatus("Connected to Metabolomics DB!");
	} else {
		setStatus("Failed to connect to MetabolomicsDB");
	}
        */

        guiForm->tabWidget->setCurrentIndex(0);

        showDataFilesTable();
        getFormValues();

        if(guiForm->watchButton->isChecked()) monitor();

        // So eventFilter() sees Shift press/release app-wide, not just while a sync button has focus
        // (needed to relabel "Sync" to "Force Sync" live as the key is held).
        qApp->installEventFilter(this);
}

void MainWindow::setStatus(QString status) {

        // "h:m:s" has no leading zeros, so e.g. 3 seconds past the minute
        // prints as "3" instead of "03" -- indistinguishable from "30" at a
        // glance. Zero-pad every field so the timestamp is unambiguous.
        QString nowDate = QDate::currentDate().toString("yyyyMMdd");
        QString nowTime = QTime::currentTime().toString("hh:mm:ss ap");
	//guiForm->statusLabel->setText(status);
        QString line = "[" + nowDate + "] " + nowTime + ": " + status;
        guiForm->logWidget->appendPlainText(line);

        if (logFile.isOpen()) {
            QTextStream(&logFile) << line << "\n";
            logFile.flush();
        }

        static const int kMaxLogLines = 100000;
        QTextDocument *logDoc = guiForm->logWidget->document();
        if (logDoc->blockCount() > kMaxLogLines) {
            QTextCursor cursor(logDoc);
            cursor.movePosition(QTextCursor::Start);
            cursor.movePosition(QTextCursor::NextBlock, QTextCursor::KeepAnchor, logDoc->blockCount() - kMaxLogLines);
            cursor.removeSelectedText();
        }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease) {
        QKeyEvent *keyEvent = static_cast<QKeyEvent*>(event);
        if (keyEvent->key() == Qt::Key_Shift) {
            bool shiftHeld = event->type() == QEvent::KeyPress;
            foreach (const GcsSyncTargetWidgets &w, gcsSyncTargetWidgets) {
                w.syncButton->setText(shiftHeld ? "Force Sync" : "Sync");
            }
            foreach (const OtherSyncTargetWidgets &w, otherSyncTargetWidgets) {
                w.syncButton->setText(shiftHeld ? "Force Sync" : "Sync");
            }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

bool MainWindow::checkParameters() {
	QDir s(sourceFolder);

	bool ok=true;
	if (!s.exists()) { setStatus("Source Path doesn't exists"); return 0;
		guiForm->sourceFolderEdit->setFrame(true);
		ok=false;
	}

	QDir d(destFolder);
	if (!d.exists()) { setStatus("Destination Path doesn't exists"); return 0;
		guiForm->sourceFolderEdit->setFrame(true);
		ok=false;
	}


	return ok;
}

void MainWindow::selectDestFolder() {
	QString dir =QFileDialog::getExistingDirectory(this,".");
	destFolder = dir+ "/";
	guiForm->destFolderEdit->setText(dir);
}

void MainWindow::selectSourceFolder() {
	QString dir = QFileDialog::getExistingDirectory(this,".");
	sourceFolder = dir + "/";
	guiForm->sourceFolderEdit->setText(dir);
}

void MainWindow::stopAllJobs() {
	foreach (MzWatcherBackgroundJob *job, outstandingJobs) {
		if (commandQueue->tryTake(job)) {
			job->skipQueued();
		} else {
			job->cancel();
		}
	}
}

void MainWindow::updateScheduledActionsLabel() {
	int conversions = 0;
	int fileSyncs = 0;
	int warningEmails = 0;
	int fileSyncGroups = 0;
	int sourceFolderScans = 0;
	foreach (MzWatcherBackgroundJob *job, outstandingJobs) {
		switch (job->type()) {
			case MzWatcherBackgroundJob::CONVERSION: conversions++; break;
			case MzWatcherBackgroundJob::FILE_SYNC: fileSyncs++; break;
			case MzWatcherBackgroundJob::FILE_SYNC_GROUP: fileSyncGroups++; break;
			case MzWatcherBackgroundJob::SOURCE_FOLDER_SCAN: sourceFolderScans++; break;
			default: warningEmails++; break;
		}
	}

	if (conversions == 0 && fileSyncs == 0 && warningEmails == 0 && fileSyncGroups == 0 && sourceFolderScans == 0) {
        guiForm->scheduledActionsLabel->setText("No Currently Scheduled Actions.");
		return;
	}

	QStringList parts;
	if (conversions > 0) parts << QString::number(conversions) + " Conversions";
	if (fileSyncs > 0) parts << QString::number(fileSyncs) + " File Syncs";
    if (fileSyncGroups > 0) parts << QString::number(fileSyncGroups) + " Batch File Syncs";
    if (sourceFolderScans > 0) parts << QString::number(sourceFolderScans) + " Source Folder Scans";
	if (warningEmails > 0) parts << QString::number(warningEmails) + " Warning Emails";
	guiForm->scheduledActionsLabel->setText("Scheduled Actions: " + parts.join(", "));
}

void MainWindow::tickScheduledActionsCountdown() {
	static const int kRescanIntervalSeconds = 5;
	static int secondsRemaining = kRescanIntervalSeconds;

	guiForm->queueCheckLabel->setText(QString("[Queue Check in %1s]").arg(secondsRemaining - 1));

	if (--secondsRemaining <= 0) {
		updateScheduledActionsLabel();
		secondsRemaining = kRescanIntervalSeconds;
	}
}


void MainWindow::processSelectedFiles() {
	QStringList selectedfiles;

	foreach(QTreeWidgetItem* item, guiForm->treeWidget->selectedItems() ) {
                selectedfiles << item->text(2);
	}

	foreach (QString filename, selectedfiles) {
                processFile(filename);
	}
        guiForm->treeWidget->clearSelection();
}

void MainWindow::monitor() {

        int timeoutMin = guiForm->monitorTimeout->value();
        setStatus("TimeOut=" + QString::number(timeoutMin));
        setStatus("watchButtonState=" + QString::number(guiForm->watchButton->isChecked()));
        setStatus("timeOut=" + QString::number(timeoutMin*1000));


        if (guiForm->watchButton->isChecked() && timeoutMin > 0) {
            if(timerId) this->killTimer(timerId);
            timerId = this->startTimer(timeoutMin*1000); // time in msec
            setStatus("Starting monitoring service." + QString::number(timerId));
        } else if (timerId!=0) {
            setStatus("Killing monitoring service." + QString::number(timerId));

            this->killTimer(timerId);
            timerId=0;
        }

       updateButtonColors();
}

void MainWindow::getFormValues() {
        //setStatus("Updating Form Values");
	sourceFolder = guiForm->sourceFolderEdit->text();
	destFolder = guiForm->destFolderEdit->text();
	convertCommand=guiForm->commandEdit->text();
	extension = guiForm->extensionEdit->text().remove(QRegularExpression("^\\."));
	maxDayDiff = guiForm->dayDiffBox->value();

	warningComputerName = guiForm->warningComputerNameEdit->text();
	warningEmailAddresses = guiForm->warningEmailAddressesEdit->text();
	QString newMailerConfigFile = guiForm->mailerConfigFileEdit->text();
	if (newMailerConfigFile != mailerConfigFile) {
	    mailerConfigFile = newMailerConfigFile;
	    importMailerConfigFileValues();
	}

        //convert windows backslash to unix forward slash
	sourceFolder = sourceFolder.replace("\\","\057"); // not "\/"
        destFolder = destFolder.replace("\\","\057");
	// didn't just do "/" as it messed up the Mac Emacs C++ mode


}

void MainWindow::updateFileList() {
        //setStatus("Updating file list");
	directoryList.clear();
        guiForm->monitorDial->setStyleSheet("background: yellow;");
        guiForm->monitorDial->setToolTip("Scanning the Source Folder right now.");
	setCursor(Qt::WaitCursor);
        getDBFileList();
        getFileList(sourceFolder);
	showDataFilesTable();
        processChangedFiles();
	setCursor(Qt::ArrowCursor);
        updateButtonColors();

}

void MainWindow::updateButtonColors() {

    if (timerId) {
        guiForm->monitorDial->setStyleSheet("background: green;");
        guiForm->monitorDial->setToolTip("Watch Folder is ON: mzWatcher is actively monitoring the Source Folder and will automatically convert files once they stop changing.");
    } else {
        guiForm->monitorDial->setStyleSheet("background: red;");
        guiForm->monitorDial->setToolTip("Watch Folder is OFF: mzWatcher is not monitoring the Source Folder. Nothing will be converted automatically until you click Watch Folder. This is not an error -- it just means automatic monitoring is currently disabled.");
    }
}

void MainWindow::processChangedFiles() {
    if(!guiForm->watchButton->isChecked()) return;

    int minFileSize = guiForm->minimumsFileSize->value();
    int waitTime    = guiForm->converter_waitTime->value()*60;
    QDateTime now = QDateTime::currentDateTime();
    int oneday = 3600*24; // if file is too old.. don't autoconvert

    foreach(QString file, dbFiles.keys()) {
        if (convertedFiles.contains(file)) continue;

        QFileInfo fi(file);
        int ageSec = now.secsTo(fi.lastModified())*-1;
        if (ageSec >= oneday) continue; // too old -- don't touch stale leftovers

        qint64 currentSize = effectiveFileSize(fi);
        if (currentSize <= minFileSize) continue;

        if (fi.isDir() && fi.suffix().compare("d", Qt::CaseInsensitive) == 0
                && isRapidFireRunDisconnected(file)) {
            setStatus(tr("RapidFire disconnect detected -- converting immediately: \"%1\"").arg(file));
            processFile(file);
            continue;
        }

        // Two independent "don't rush it" floors, both must have elapsed:
        //
        // 1. secsSinceFirstDetected (persisted in the DB, survives restarts):
        //    a brand-new file/.d bundle must sit for at least waitTime before
        //    ever being eligible, regardless of what its size looks like.
        //
        // 2. secsSinceLastChange (in-memory, re-verified every scan): the
        //    size must not have changed on ANY scan for the full waitTime,
        //    not merely "be equal to what it was the very first time we saw
        //    it." That single-snapshot comparison is what let a bursty
        //    writer (data flushed to disk every few minutes rather than
        //    continuously) slip through: a run that takes much longer than
        //    waitTime can still show zero observed growth across one
        //    particular polling gap purely by coincidence, which looked
        //    identical to "already finished" and triggered a premature
        //    conversion (and a false size-warning email) while the
        //    acquisition was still very much in progress. Recorded in
        //    getFileList() every time a size differs from the previous scan,
        //    so any later growth resets this clock.
        int secsSinceFirstDetected = firstDetectedTimes.value(file, now).secsTo(now);
        if (secsSinceFirstDetected <= waitTime) continue;

        int secsSinceLastChange = lastSizeChangeTimes.value(file, now).secsTo(now);
        if (secsSinceLastChange <= waitTime) continue;

        setStatus(tr("Processing stable file: \"%1\" ").arg(file));
        processFile(file);
    }

}

// Issue 872: the watch-timer's automatic counterpart to processChangedFiles()/getFileList(),
// run on a background thread via SourceFileScanWorker instead of inline on the GUI thread, so
// an automatic scan never blocks the GUI. Also runs the Converted File Sync catch-up (main file
// + Additional Files) on every scan rather than only when the manual Sync button is clicked --
// this is what actually fixes Issue 872 (an Additional File that doesn't exist yet the instant
// its mzML finishes converting was never picked up again until someone clicked Sync by hand).
//
// Snapshotting dbFiles/fileList/etc. and querying the DB here (not in the worker) is required,
// not a stylistic choice -- see syncGcsTarget()'s comment: QSqlDatabase/QSqlQuery and widgets
// both have to stay on the GUI thread.
void MainWindow::enqueueSourceFolderScan() {
    getDBFileList();

    int minFileSize = guiForm->minimumsFileSize->value();
    int waitTime = guiForm->converter_waitTime->value() * 60;
    QString destFileFormat = guiForm->destFileFormatBox->currentText();

    QSqlQuery query(DB);
    query.prepare("select filename from datafiles where fileConverted=1");
    QStringList convertedFilenames;
    if (query.exec()) {
        while (query.next()) {
            convertedFilenames << query.value(0).toString();
        }
    }

    QVector<SourceFileScanWorker::GcsTarget> gcsTargets;
    QHash<QString, QHash<QString, qint64>> knownUploadsByBucket;
    foreach (const GcsSyncTarget &target, collectGcsSyncTargets()) {
        SourceFileScanWorker::GcsTarget gcsTarget;
        gcsTarget.bucket = target.bucket;
        gcsTarget.keyFile = target.keyFile;
        gcsTarget.additionalFiles = target.additionalFiles;
        gcsTargets.append(gcsTarget);

        QSqlQuery syncedQuery(DB);
        syncedQuery.prepare("select filePath, fileSize from converted_file_sync where bucket=?");
        syncedQuery.addBindValue(target.bucket);
        QHash<QString, qint64> knownUploads;
        if (syncedQuery.exec()) {
            while (syncedQuery.next()) {
                knownUploads.insert(syncedQuery.value(0).toString(), syncedQuery.value(1).toLongLong());
            }
        }
        knownUploadsByBucket.insert(target.bucket, knownUploads);
    }

    SourceFileScanWorker *worker = new SourceFileScanWorker(
            sourceFolder, destFolder, extension, destFileFormat, minFileSize, waitTime, maxDayDiff,
            dbFiles, convertedFiles, firstDetectedTimes, fileList, lastSizeChangeTimes,
            gcsTargets, convertedFilenames, knownUploadsByBucket, outstandingCommandKeys,
            [this](const QString &bucket, const QString &filePath, qint64 fileSize) {
                recordConvertedFileSyncUpload(bucket, filePath, fileSize);
            });

    // Connected before enqueueCommand() starts the job -- it may begin running (and emit
    // started()) on a pool thread as soon as it's queued, so the connection has to exist first.
    connect(worker, &MzWatcherBackgroundJob::started, this, [this]() {
        guiForm->monitorDial->setStyleSheet("background: yellow;");
        guiForm->monitorDial->setToolTip("Scanning the Source Folder right now.");
    });

    enqueueCommand(worker, [this, worker](bool success) {
        foreach (const QString &file, worker->takeNewFiles()) {
            insertFileInfo(file);
        }

        const QHash<QString, qint64> scannedFileList = worker->takeUpdatedFileList();
        for (auto it = scannedFileList.constBegin(); it != scannedFileList.constEnd(); ++it) {
            fileList[it.key()] = it.value();
        }
        const QHash<QString, QDateTime> scannedChangeTimes = worker->takeUpdatedLastSizeChangeTimes();
        for (auto it = scannedChangeTimes.constBegin(); it != scannedChangeTimes.constEnd(); ++it) {
            lastSizeChangeTimes[it.key()] = it.value();
        }

        showDataFilesTable();

        foreach (CommandJob *job, worker->takeJobs()) {
            enqueueCommand(job);
        }

        foreach (const QString &file, worker->takeReadyToConvertFiles()) {
            processFile(file);
        }

        // Restores monitorDial to green -- this function only ever runs while watching is on
        // (see timerEvent()), so updateButtonColors() always lands on the "watching" green here.
        updateButtonColors();
    });
}

void MainWindow::timerEvent(QTimerEvent* event) {
       if (event->timerId() == timerId) {
           getFormValues();
           if(checkParameters()) enqueueSourceFolderScan();
           return;
       }

       for (int i = 0; i < otherSyncTargetWidgets.size(); ++i) {
           if (otherSyncTargetWidgets[i].watchTimerId == event->timerId()) {
               scanOtherSyncTarget(otherSyncTargetWidgets[i].rowWidget);
               return;
           }
       }
}


bool MainWindow::isConvertibleMatch(const QString &entryName, const QString &extension) {
    if (extension.isEmpty()) return false;
    return entryName.endsWith(extension, Qt::CaseInsensitive);
}

bool MainWindow::copyRecursively(const QString &sourcePath, const QString &destPath) {
    QFileInfo sourceInfo(sourcePath);
    if (!sourceInfo.exists()) return false;

    if (sourceInfo.isDir()) {
        QDir destDir(destPath);
        if (!destDir.exists() && !destDir.mkpath(destPath)) return false;

        QDir sourceDir(sourcePath);
        const QFileInfoList entries = sourceDir.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
        foreach (const QFileInfo &entry, entries) {
            const QString childDestPath = destPath + "/" + entry.fileName();
            if (!copyRecursively(entry.absoluteFilePath(), childDestPath)) return false;
        }
        return true;
    }

    if (QFile::exists(destPath)) QFile::remove(destPath);
    return QFile::copy(sourcePath, destPath);
}

QString MainWindow::buildGcsObjectPath(const QString &destFolder, const QString &convertedFilePath) {
    QString normalizedDestFolder = destFolder;
    if (!normalizedDestFolder.isEmpty() && !normalizedDestFolder.endsWith("/")) {
        normalizedDestFolder += "/";
    }

    QString relativePath = convertedFilePath;
    if (!normalizedDestFolder.isEmpty() && relativePath.startsWith(normalizedDestFolder)) {
        relativePath = relativePath.mid(normalizedDestFolder.length());
    }
    while (relativePath.startsWith("/")) {
        relativePath.remove(0, 1);
    }
    return relativePath;
}

QStringList MainWindow::buildGcsUploadCommand(const QString &gcsKeyFile, const QString &targetBucket, const QString &localFilePath, const QString &objectPath) {
    if (gcsKeyFile.isEmpty() || targetBucket.isEmpty()) return QStringList();

    QString destUrl = "gs://" + targetBucket + "/" + objectPath;
    return QStringList()
        << "gsutil"
        << "-o" << QString("Credentials:gs_service_key_file=%1").arg(gcsKeyFile)
        << "cp" << localFilePath << destUrl;
}

QStringList MainWindow::additionalFileCandidates(const QString &sourceFile, const QString &destFileDir, const QString &fileName) {
    QStringList candidates;

    //check where the converted file will be sent
    candidates << destFileDir + "/" + fileName;

    //check alongside raw file (e.g., thermo .RAW file or Agilent .d folder)
    candidates << QFileInfo(sourceFile).absolutePath() + "/" + fileName;

    //check inside the raw file, if it is a directory (e.g., Agilent .d folder)
    if (QFileInfo(sourceFile).isDir()) {
        candidates << sourceFile + "/" + fileName;
    }
    return candidates;
}

void MainWindow::uploadConvertedFileToGcs(const QString &sourceFilePath, const QString &localConvertedFile) {
    // One gsutil invocation per configured sync target, run sequentially via
    // commandQueue -- a row with either field unset is skipped (R11), same
    // gating as the old single-target settings.
    foreach (const GcsSyncTarget &target, collectGcsSyncTargets()) {
        uploadFileToGcsTarget(target, sourceFilePath, localConvertedFile);
    }
}

void MainWindow::enqueueCommand(MzWatcherBackgroundJob *job, std::function<void(bool success)> onFinished) {
    QString key = job->commandKey();
    if (outstandingCommandKeys.contains(key)) {
        setStatus("Skipping duplicate command already queued/running: " + key);
        delete job;
        return;
    }

    // tryTake() deletes an autoDelete runnable it successfully evicts, same as a normal run would --
    // we need the pointer to stay valid until our own finished handling below runs, so we take ownership.
    job->setAutoDelete(false);
    outstandingJobs.insert(job);
    outstandingCommandKeys.insert(key);
    connect(job, &CommandJob::finished, this, [this, job, key, onFinished](bool success) {
        outstandingJobs.remove(job);
        outstandingCommandKeys.remove(key);

        // Avoiding logging successful SOURCE_FOLDER_SCAN runs to avoid filling up log file
        bool isRoutineScan = job->type() == MzWatcherBackgroundJob::SOURCE_FOLDER_SCAN;
        if (!success || !isRoutineScan) {
            setStatus(QString(success ? "Job succeeded: " : "Job failed: ") + "'" + job->commandKey() + "'");
        }

        // Failing CommandJob turns the dial red (CommandJob: actual system call)
        if (!success && dynamic_cast<CommandJob*>(job)) {
            guiForm->monitorDial->setStyleSheet("background: red;");
            guiForm->monitorDial->setToolTip("A background command failed -- check the Process Log for details.");
        }

        if (job->onFinished()) job->onFinished()(success);
        if (onFinished) onFinished(success);
        job->deleteLater();
    });
    commandQueue->start(job);
}

void MainWindow::uploadFileToGcsTarget(const GcsSyncTarget &target, const QString &sourceFilePath, const QString &localConvertedFile) {
    QString objectPath = buildGcsObjectPath(destFolder, localConvertedFile);
    QString destFileDir = QFileInfo(localConvertedFile).absolutePath();
    QString bucket = target.bucket;

    qint64 currentSize = QFileInfo(localConvertedFile).size();
    if (lookupConvertedFileSyncUpload(bucket, localConvertedFile) != currentSize) {
        QStringList command = buildGcsUploadCommand(target.keyFile, target.bucket, localConvertedFile, objectPath);
        if (!command.isEmpty()) {
            setStatus("Uploading to \"gs://" + target.bucket + "/" + objectPath + "\"");
            enqueueCommand(new CommandJob(command.first(), command.mid(1), CommandJob::FILE_SYNC), [this, bucket, localConvertedFile, currentSize](bool success) {
                if (success) recordConvertedFileSyncUpload(bucket, localConvertedFile, currentSize);
            });
        }
    }

    foreach (const QString &additionalFile, target.additionalFiles.split(",")) {
        QString fileName = additionalFile.trimmed();
        if (fileName.isEmpty()) continue;

        foreach (const QString &additionalFilePath, additionalFileCandidates(sourceFilePath, destFileDir, fileName)) {
            QFileInfo additionalFileInfo(additionalFilePath);
            if (!additionalFileInfo.exists()) continue;
            qint64 additionalCurrentSize = additionalFileInfo.size();
            if (lookupConvertedFileSyncUpload(bucket, additionalFilePath) == additionalCurrentSize) continue;

            QString additionalObjectPath = buildGcsObjectPath(destFolder, destFileDir + "/" + fileName);
            QStringList additionalCommand = buildGcsUploadCommand(target.keyFile, target.bucket, additionalFilePath, additionalObjectPath);
            if (additionalCommand.isEmpty()) continue;

            setStatus("Uploading to \"gs://" + target.bucket + "/" + additionalObjectPath + "\"");
            enqueueCommand(new CommandJob(additionalCommand.first(), additionalCommand.mid(1), CommandJob::FILE_SYNC), [this, bucket, additionalFilePath, additionalCurrentSize](bool success) {
                if (success) recordConvertedFileSyncUpload(bucket, additionalFilePath, additionalCurrentSize);
            });
        }
    }
}

void MainWindow::syncGcsTarget(const GcsSyncTarget &target, bool forceSync) {

    // Retrieve all necessary DB information on the GUI thread (required per SQL rules)
    QSqlQuery query(DB);
    query.prepare("select filename from datafiles where fileConverted=1");
    if (!query.exec()) return;

    QStringList convertedFilenames;
    while (query.next()) {
        convertedFilenames << query.value(0).toString();
    }

    // Left empty when forcing -- SyncScanWorker::evaluateFile() only skips a file that's
    // already in knownUploads at its current size, so an empty map re-uploads everything.
    QHash<QString, qint64> knownUploads;
    if (!forceSync) {
        QSqlQuery syncedQuery(DB);
        syncedQuery.prepare("select filePath, fileSize from converted_file_sync where bucket=?");
        syncedQuery.addBindValue(target.bucket);
        if (!syncedQuery.exec()) return;

        while (syncedQuery.next()) {
            knownUploads.insert(syncedQuery.value(0).toString(), syncedQuery.value(1).toLongLong());
        }
    }

    //prepare to work in background thread
    QString destFileFormat = guiForm->destFileFormatBox->currentText();
    SyncScanWorker *worker = new SyncScanWorker(convertedFilenames, knownUploads, target.bucket, target.keyFile,
            sourceFolder, destFolder, extension, destFileFormat, target.additionalFiles,
            [this](const QString &bucket, const QString &filePath, qint64 fileSize) {
                recordConvertedFileSyncUpload(bucket, filePath, fileSize);
            });

    //inner lambda function is the onFinished callback, once this worker has successfully completed,
    //all of the file sync jobs it creates make their way into the queue.
    enqueueCommand(worker, [this, worker](bool success) {
        foreach (CommandJob *job, worker->takeFileSyncJobs()) {
            enqueueCommand(job);
        }
    });
}

void MainWindow::uploadFileToOtherTarget(const OtherSyncTarget &target, const QString &filePath, const QString &objectPath, std::function<void(bool success)> onFinished) {
    QStringList command = buildGcsUploadCommand(target.keyFile, target.bucket, filePath, objectPath);
    if (command.isEmpty()) { if (onFinished) onFinished(false); return; }

    setStatus("Uploading to \"gs://" + target.bucket + "/" + objectPath + "\"");
    // QProcess wants the executable ("gsutil") and its arguments separately, not one flat list.
    enqueueCommand(new CommandJob(command.first(), command.mid(1), CommandJob::FILE_SYNC), onFinished);
}

void MainWindow::recordOtherSyncUpload(const QString &bucket, const QString &localDirectory, const QString &filePath, qint64 fileSize) {
    QSqlQuery query(DB);
    query.prepare("insert or replace into other_file_sync(bucket,localDirectory,filePath,fileSize,modTime,uploadedTime) values(?,?,?,?,?,?)");
    query.addBindValue(bucket);
    query.addBindValue(localDirectory);
    query.addBindValue(filePath);
    query.addBindValue(fileSize);
    query.addBindValue(QFileInfo(filePath).lastModified().toString("yyyy-MM-dd hh:mm:ss"));
    query.addBindValue(QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss"));
    if (!query.exec()) setStatus("recordOtherSyncUpload: " + query.lastError().text());
}

qint64 MainWindow::lookupOtherSyncUpload(const QString &bucket, const QString &filePath) {
    QSqlQuery query(DB);
    query.prepare("select fileSize from other_file_sync where bucket=? and filePath=?");
    query.addBindValue(bucket);
    query.addBindValue(filePath);
    if (!query.exec() || !query.next()) return -1;
    return query.value(0).toLongLong();
}

void MainWindow::recordConvertedFileSyncUpload(const QString &bucket, const QString &filePath, qint64 fileSize) {
    QSqlQuery query(DB);
    query.prepare("insert or replace into converted_file_sync(bucket,filePath,fileSize,modTime,uploadedTime) values(?,?,?,?,?)");
    query.addBindValue(bucket);
    query.addBindValue(filePath);
    query.addBindValue(fileSize);
    query.addBindValue(QFileInfo(filePath).lastModified().toString("yyyy-MM-dd hh:mm:ss"));
    query.addBindValue(QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss"));
    if (!query.exec()) setStatus("recordConvertedFileSyncUpload: " + query.lastError().text());
}

qint64 MainWindow::lookupConvertedFileSyncUpload(const QString &bucket, const QString &filePath) {
    QSqlQuery query(DB);
    query.prepare("select fileSize from converted_file_sync where bucket=? and filePath=?");
    query.addBindValue(bucket);
    query.addBindValue(filePath);
    if (!query.exec() || !query.next()) return -1;
    return query.value(0).toLongLong();
}

void MainWindow::syncOtherTarget(const OtherSyncTarget &target, bool forceSync) {
    // Left empty when forcing -- OtherFileSyncScanWorker::run() only skips a file that's
    // already in knownUploads at its current size, so an empty map re-uploads everything.
    QHash<QString, qint64> knownUploads;
    if (!forceSync) {
        QSqlQuery syncedQuery(DB);
        syncedQuery.prepare("select filePath, fileSize from other_file_sync where bucket=?");
        syncedQuery.addBindValue(target.bucket);
        if (!syncedQuery.exec()) return;

        while (syncedQuery.next()) {
            knownUploads.insert(syncedQuery.value(0).toString(), syncedQuery.value(1).toLongLong());
        }
    }

    QString localDirectory = target.localDirectory;
    OtherFileSyncScanWorker *worker = new OtherFileSyncScanWorker(target.localDirectory, target.nameRegex,
            knownUploads, target.bucket, target.keyFile,
            [this, localDirectory](const QString &bucket, const QString &filePath, qint64 fileSize) {
                recordOtherSyncUpload(bucket, localDirectory, filePath, fileSize);
            });

    enqueueCommand(worker, [this, worker](bool success) {
        foreach (CommandJob *job, worker->takeFileSyncJobs()) {
            enqueueCommand(job);
        }
    });
}

qint64 MainWindow::totalDirectorySize(const QString &dirPath) {
    QFileInfo info(dirPath);
    if (!info.exists()) return 0;
    if (!info.isDir()) return info.size();

    qint64 total = 0;
    QDir dir(dirPath);
    const QFileInfoList entries = dir.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
    foreach (const QFileInfo &entry, entries) {
        if (entry.isDir()) {
            total += totalDirectorySize(entry.absoluteFilePath());
        } else {
            total += entry.size();
        }
    }
    return total;
}

qint64 MainWindow::effectiveFileSize(const QFileInfo &fi) {
    return fi.isDir() ? totalDirectorySize(fi.absoluteFilePath()) : fi.size();
}

bool MainWindow::isRapidFireRunDisconnected(const QString &dotDPath) {
    // priority: batch.log file at same level as .d folder
    // fallback: look inside .d folder for batch.log
    QString batchLevelLog = QDir(QFileInfo(dotDPath).absolutePath()).filePath("batch.log");
    QString batchLogPath = QFileInfo(batchLevelLog).exists() ? batchLevelLog : QDir(dotDPath).filePath("batch.log");

    QFile batchLog(batchLogPath);
    if (!batchLog.open(QIODevice::ReadOnly | QIODevice::Text)) return false;

    QStringList lastLines;
    QTextStream in(&batchLog);
    while (!in.atEnd()) {
        lastLines.append(in.readLine());
        if (lastLines.size() > 200) lastLines.removeFirst();
    }

    return lastLines.join("\n").contains("<RapidFire>: RFMassHunterS:Task: Run Disconnect");
}

qint64 MainWindow::thresholdInBytes(double threshold, const QString &unit) {
    // Decimal/SI units (kB=1000, MB=1,000,000, GB=1,000,000,000), not
    // binary KiB/MiB/GiB -- matches what end users expect from these labels.
    if (unit.compare("GB", Qt::CaseInsensitive) == 0) return (qint64)(threshold * 1000000000.0);
    if (unit.compare("MB", Qt::CaseInsensitive) == 0) return (qint64)(threshold * 1000000.0);
    return (qint64)(threshold * 1000.0); // kB (also the fallback for anything unrecognized)
}

int MainWindow::findMatchingSizeWarningRule(const QVector<SizeWarningRule> &rules, const QString &fileName) {
    for (int i = 0; i < rules.size(); ++i) {
        const QString &pattern = rules.at(i).regex;
        if (pattern.isEmpty()) continue; // a blank regex never matches, rather than matching everything
        QRegularExpression re(pattern, QRegularExpression::CaseInsensitiveOption);
        if (!re.isValid()) continue; // an unparsable regex is ignored, not a hard error
        if (re.match(fileName).hasMatch()) return i;
    }
    return -1;
}

QStringList MainWindow::parseEmailRecipients(const QString &commaSeparated) {
    QStringList result;
    const QStringList parts = commaSeparated.split(",");
    foreach (const QString &part, parts) {
        QString trimmed = part.trimmed();
        if (!trimmed.isEmpty()) result << trimmed;
    }
    return result;
}

QString MainWindow::buildWarningEmailSubject(const QString &fileName) {
    return "LOW FILE SIZE WARNING: " + fileName;
}

QString MainWindow::buildWarningEmailBody(const QString &fileName, double fileSize, double threshold, const QString &unit, const QString &computerName) {
    QString text = QString("WARNING: file '%1' has size %2 %3, which is below the warning threshold of %4 %3.")
        .arg(fileName)
        .arg(fileSize)
        .arg(unit)
        .arg(threshold);
    if (!computerName.isEmpty()) {
        text += QString("\n\nThis warning was delivered from the computer named '%1'.").arg(computerName);
    }
    text += "\n\nPlease check the instrument ASAP.";
    return text;
}

QHash<QString,QString> MainWindow::parseMailerConfigFile(const QString &filePath) {
    QHash<QString,QString> result;
    if (filePath.isEmpty()) return result;

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return result;

    QTextStream in(&file);
    while (!in.atEnd()) {
        QString line = in.readLine().trimmed();
        if (line.isEmpty() || line.startsWith("#")) continue;

        int eq = line.indexOf('=');
        if (eq <= 0) continue; // not a KEY=VALUE line -- ignore rather than fail the whole file

        QString key = line.left(eq).trimmed();
        QString value = line.mid(eq + 1).trimmed();
        if (!key.isEmpty()) result[key] = value;
    }
    file.close();
    return result;
}

QVector<MainWindow::GcsSyncTarget> MainWindow::collectGcsSyncTargets() const {
    QVector<GcsSyncTarget> targets;
    targets.reserve(gcsSyncTargetWidgets.size());
    foreach (const GcsSyncTargetWidgets &w, gcsSyncTargetWidgets) {
        GcsSyncTarget target;
        target.bucket = w.bucketEdit->text();
        target.keyFile = w.keyFileEdit->text();
        target.additionalFiles = w.additionalFilesEdit->text();
        targets.append(target);
    }
    return targets;
}

QVector<MainWindow::SizeWarningRule> MainWindow::collectSizeWarningRules() const {
    QVector<SizeWarningRule> rules;
    rules.reserve(warningSizeRuleWidgets.size());
    foreach (const SizeWarningRuleWidgets &w, warningSizeRuleWidgets) {
        SizeWarningRule rule;
        rule.regex = w.regexEdit->text();
        rule.threshold = w.thresholdSpinBox->value();
        rule.unit = w.unitBox->currentText();
        rules.append(rule);
    }
    return rules;
}

void MainWindow::checkAndSendSizeWarning(const QFileInfo &sourceFileInfo) {
    // Both settings must be set, mirroring the GCS upload gating pattern (R11).
    if (!guiForm->automaticWarningsCheckBox->isChecked()) return;

    QHash<QString,QString> config = parseMailerConfigFile(mailerConfigFile);
    if (config.value("EMAIL_ADDRESS").isEmpty() || config.value("EMAIL_PASSWORD").isEmpty()) return;

    // Rules are an allowlist, evaluated top-down: a file that matches no
    // rule's regex gets no size check at all, not a fallback threshold.
    QVector<SizeWarningRule> rules = collectSizeWarningRules();
    int matchIndex = findMatchingSizeWarningRule(rules, sourceFileInfo.fileName());
    if (matchIndex < 0) return;
    const SizeWarningRule &rule = rules.at(matchIndex);

    qint64 sourceSizeBytes = effectiveFileSize(sourceFileInfo);
    qint64 thresholdBytes = thresholdInBytes(rule.threshold, rule.unit);

    if (sourceSizeBytes >= thresholdBytes) return;

    // Recipients are unrestricted -- any address the user configures, not
    // limited to any particular domain.
    QStringList recipients = parseEmailRecipients(warningEmailAddresses);
    if (recipients.isEmpty()) {
        setStatus("Skipping size-warning email for \"" + sourceFileInfo.fileName() + "\": no recipients configured");
        return;
    }

    double unitDivisor = 1000.0;
    if (rule.unit.compare("MB", Qt::CaseInsensitive) == 0) unitDivisor = 1000000.0;
    else if (rule.unit.compare("GB", Qt::CaseInsensitive) == 0) unitDivisor = 1000000000.0;

    double fileSizeInUnit = (double)sourceSizeBytes / unitDivisor;

    QString subject = buildWarningEmailSubject(sourceFileInfo.fileName());
    QString body = buildWarningEmailBody(sourceFileInfo.fileName(), fileSizeInUnit, (double)rule.threshold, rule.unit, warningComputerName);

    // Logged unconditionally, independent of whether sendWarningEmail() can
    // actually deliver it (e.g. non-Windows, where it can't) -- so the
    // warning is always visible in the log even when no email goes out.
    setStatus("SIZE WARNING: " + subject + " -- " + body);

    setStatus("Sending size-warning email for \"" + sourceFileInfo.fileName() + "\" to \"" + recipients.join(", ") + "\"");
    sendWarningEmail(recipients, subject, body);
}

void MainWindow::sendWarningEmail(const QStringList &recipients, const QString &subject, const QString &body) {
#ifndef Q_OS_WIN
    Q_UNUSED(recipients);
    Q_UNUSED(subject);
    Q_UNUSED(body);
    // Email delivery is implemented via PowerShell's Send-MailMessage (see
    // the #else branch below), which only exists on Windows. Rather than
    // silently doing nothing on macOS/Linux, say so explicitly -- the
    // warning itself was already logged unconditionally by the caller.
    setStatus("Email not available on this platform (Windows only) -- warning was not emailed.");
    return;
#else
    QHash<QString,QString> config = parseMailerConfigFile(mailerConfigFile);
    QString emailAddress = config.value("EMAIL_ADDRESS");
    QString emailPassword = config.value("EMAIL_PASSWORD");
    // Optional, defaulting to Gmail's: this file can point at any SMTP
    // provider, it just assumes Gmail's when the user doesn't say otherwise.
    QString smtpServer = config.value("SMTP_SERVER", "smtp.gmail.com");
    QString smtpPort = config.value("SMTP_PORT", "587");

    if (emailAddress.isEmpty() || emailPassword.isEmpty()) {
        setStatus("Cannot send size-warning email: mailer config file \"" + mailerConfigFile + "\" is missing EMAIL_ADDRESS or EMAIL_PASSWORD");
        return;
    }

    // A fixed, static script: every dynamic value (recipients, subject, body
    // -- any of which may contain arbitrary user-entered text) is passed
    // through environment variables PowerShell reads as plain strings, never
    // interpolated into the script's own text, so there's no shell-injection
    // vector here. The password travels the same way specifically so it
    // never appears on this (or any) process's own command line, which is
    // visible to any other user on the machine via Task Manager/tasklist
    // without special privileges -- an environment variable scoped to this
    // one child process is a meaningfully better, if not perfect, place for
    // a short-lived secret.
    QString scriptContents =
        "$ErrorActionPreference = \"Stop\"\n"
        "try {\n"
        "    $to = $env:MZWATCHER_MAIL_TO -split \",\"\n"
        "    $securePwd = ConvertTo-SecureString $env:MZWATCHER_MAIL_PASSWORD -AsPlainText -Force\n"
        "    $cred = New-Object System.Management.Automation.PSCredential($env:MZWATCHER_MAIL_FROM, $securePwd)\n"
        "    Send-MailMessage -To $to -From $env:MZWATCHER_MAIL_FROM -Subject $env:MZWATCHER_MAIL_SUBJECT -Body $env:MZWATCHER_MAIL_BODY -SmtpServer $env:MZWATCHER_MAIL_SERVER -Port ([int]$env:MZWATCHER_MAIL_PORT) -UseSsl -Credential $cred\n"
        "} catch {\n"
        "    Write-Error $_.Exception.Message\n"
        "    exit 1\n"
        "}\n";

    QString scriptPath = QDir::tempPath() + "/mzwatcher_send_mail.ps1";
    QFile scriptFile(scriptPath);
    if (!scriptFile.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
        setStatus("Cannot send size-warning email: failed to write temporary mailer script \"" + scriptPath + "\"");
        return;
    }
    {
        QTextStream out(&scriptFile);
        out << scriptContents;
    }
    scriptFile.close();

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("MZWATCHER_MAIL_TO", recipients.join(","));
    env.insert("MZWATCHER_MAIL_FROM", emailAddress);
    env.insert("MZWATCHER_MAIL_PASSWORD", emailPassword);
    env.insert("MZWATCHER_MAIL_SUBJECT", subject);
    env.insert("MZWATCHER_MAIL_BODY", body);
    env.insert("MZWATCHER_MAIL_SERVER", smtpServer);
    env.insert("MZWATCHER_MAIL_PORT", smtpPort);

    CommandJob *job = new CommandJob("powershell.exe", QStringList() << "-ExecutionPolicy" << "Bypass" << "-NoProfile" << "-File" << scriptPath, CommandJob::WARNING_EMAIL);
    job->setProcessEnvironment(env);
    // Fire-and-forget: runs on commandQueue like any other command, so this
    // never blocks the conversion pipeline -- same resilience principle as
    // the GCS upload feature (R12).
    enqueueCommand(job, [this](bool success) {
        if (!success) setStatus("Failed to send size-warning email -- see mailer config and credentials.");
    });
#endif
}

void MainWindow::updateMailerConfigStatus() {
    if (mailerConfigFile.isEmpty()) {
        guiForm->mailerConfigStatusLabel->setText("Mail service not configured");
        return;
    }
    QHash<QString,QString> config = parseMailerConfigFile(mailerConfigFile);

    if (config.value("EMAIL_ADDRESS").isEmpty() || config.value("EMAIL_PASSWORD").isEmpty()) {
        guiForm->mailerConfigStatusLabel->setText("Mail service not configured (file is missing EMAIL_ADDRESS or EMAIL_PASSWORD)");
    } else {
        guiForm->mailerConfigStatusLabel->setText("Mail service configured (" + config.value("EMAIL_ADDRESS") + ")");
    }
}

void MainWindow::importMailerConfigFileValues() {
    QHash<QString,QString> config = parseMailerConfigFile(mailerConfigFile);

    // A one-time value transfer, not a persistent sync: EMAIL_RECIPIENTS (if
    // present) is copied into warningEmailAddresses/the Recipients field
    // right now, at the moment this file is selected. From here on it's an
    // ordinary GUI-backed setting like any other -- the user can freely
    // overwrite it, and whatever they leave there is what gets saved to
    // QSettings on close. It is NOT reapplied just because the app restarts
    // with the same file still selected (see updateMailerConfigStatus()).
    if (!config.value("EMAIL_RECIPIENTS").isEmpty()) {
        warningEmailAddresses = config.value("EMAIL_RECIPIENTS");
        guiForm->warningEmailAddressesEdit->setText(warningEmailAddresses);
    }

    updateMailerConfigStatus();
}

void MainWindow::selectMailerConfigFile() {
    QString file = QFileDialog::getOpenFileName(this, "Select Mailer Config File", ".", "Text Files (*.txt);;All Files (*)");
    if (file.isEmpty()) return;
    mailerConfigFile = file;
    guiForm->mailerConfigFileEdit->setText(mailerConfigFile);
    importMailerConfigFileValues();
}

void MainWindow::addWarningSizeRuleClicked() {
    addWarningSizeRule(QString(), 70, "kB");
}

void MainWindow::addWarningSizeRule(const QString &regex, int threshold, const QString &unit) {
    QWidget *row = new QWidget(guiForm->warningSizeRulesContainer);
    QHBoxLayout *rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);

    QLineEdit *regexEdit = new QLineEdit(row);
    regexEdit->setPlaceholderText("Filename regex (e.g. \\.d$)");
    regexEdit->setText(regex);

    QLabel *belowLabel = new QLabel("below:", row);

    QSpinBox *thresholdSpinBox = new QSpinBox(row);
    thresholdSpinBox->setMaximum(1000000000);
    thresholdSpinBox->setValue(threshold);

    QComboBox *unitBox = new QComboBox(row);
    unitBox->addItem("kB");
    unitBox->addItem("MB");
    unitBox->addItem("GB");
    unitBox->setCurrentText(unit);

    QPushButton *deleteButton = new QPushButton("Delete", row);

    rowLayout->addWidget(regexEdit, 1);
    rowLayout->addWidget(belowLabel);
    rowLayout->addWidget(thresholdSpinBox);
    rowLayout->addWidget(unitBox);
    rowLayout->addWidget(deleteButton);

    guiForm->warningSizeRulesContainerLayout->addWidget(row);

    SizeWarningRuleWidgets w;
    w.rowWidget = row;
    w.regexEdit = regexEdit;
    w.thresholdSpinBox = thresholdSpinBox;
    w.unitBox = unitBox;
    warningSizeRuleWidgets.append(w);

    connect(deleteButton, &QPushButton::clicked, this, [this, row]() {
        removeWarningSizeRule(row);
    });
}

void MainWindow::removeWarningSizeRule(QWidget *rowWidget) {
    for (int i = 0; i < warningSizeRuleWidgets.size(); ++i) {
        if (warningSizeRuleWidgets.at(i).rowWidget == rowWidget) {
            warningSizeRuleWidgets.removeAt(i);
            break;
        }
    }
    // Remove from the layout immediately so the container's row count is
    // accurate right away; the widget itself (and the Delete button whose
    // click handler is still on the call stack) is destroyed once control
    // returns to the event loop.
    guiForm->warningSizeRulesContainerLayout->removeWidget(rowWidget);
    rowWidget->deleteLater();
}

void MainWindow::addGcsSyncTargetClicked() {
    addGcsSyncTarget(QString(), QString());
}

void MainWindow::addGcsSyncTarget(const QString &bucket, const QString &keyFile, const QString &additionalFiles) {
    // One group = two rows (bucket, then key file) that are still
    // deleted/tracked as a single unit -- only the on-screen arrangement is
    // taller instead of wider. Delete and Browse sit in the same column,
    // one per row, so they're vertically aligned with each other.
    QWidget *row = new QWidget(guiForm->gcsSyncTargetsContainer);
    row->setAutoFillBackground(true);
    QGridLayout *rowLayout = new QGridLayout(row);
    // A little padding (rather than 0) so each group's striped background
    // reads as a distinct block around its fields, not just a thin line
    // sitting flush against its neighbors.
    rowLayout->setContentsMargins(4, 4, 4, 4);

    static const QString kBorderedLineEditStyle = "border: 1px solid black;";

    QLabel *bucketLabel = new QLabel("Target GCS Bucket:", row);
    QLineEdit *bucketEdit = new QLineEdit(row);
    bucketEdit->setText(bucket);
    bucketEdit->setStyleSheet(kBorderedLineEditStyle);

    QLabel *keyFileLabel = new QLabel("GCS Service Key File:", row);
    QLineEdit *keyFileEdit = new QLineEdit(row);
    keyFileEdit->setText(keyFile);
    keyFileEdit->setStyleSheet(kBorderedLineEditStyle);

    QLabel *additionalFilesLabel = new QLabel("Additional Files:", row);
    QLineEdit *additionalFilesEdit = new QLineEdit(row);
    additionalFilesEdit->setText(additionalFiles);
    additionalFilesEdit->setStyleSheet(kBorderedLineEditStyle);
    QPushButton *syncButton = new QPushButton(QIcon(":/images/refresh.png"), "Sync", row);

    QPushButton *browseButton = new QPushButton("Browse...", row);
    QPushButton *deleteButton = new QPushButton("Delete", row);

    rowLayout->addWidget(bucketLabel, 0, 0);
    rowLayout->addWidget(bucketEdit, 0, 1);
    rowLayout->addWidget(deleteButton, 0, 2);
    rowLayout->addWidget(keyFileLabel, 1, 0);
    rowLayout->addWidget(keyFileEdit, 1, 1);
    rowLayout->addWidget(browseButton, 1, 2);
    rowLayout->addWidget(additionalFilesLabel, 2, 0);
    rowLayout->addWidget(additionalFilesEdit, 2, 1);
    rowLayout->addWidget(syncButton, 2, 2);
    rowLayout->setColumnStretch(1, 1);

    // Insert before the trailing stretch (see its addStretch() call site)
    // rather than appending, so new rows land above it, not below.
    int insertPos = guiForm->gcsSyncTargetsContainerLayout->count() - 1;
    guiForm->gcsSyncTargetsContainerLayout->insertWidget(insertPos, row);

    GcsSyncTargetWidgets w;
    w.rowWidget = row;
    w.bucketEdit = bucketEdit;
    w.keyFileEdit = keyFileEdit;
    w.additionalFilesEdit = additionalFilesEdit;
    w.syncButton = syncButton;
    gcsSyncTargetWidgets.append(w);
    restripeGcsSyncTargets();

    connect(browseButton, &QPushButton::clicked, this, [this, keyFileEdit]() {
        QString file = QFileDialog::getOpenFileName(this, "Select GCS Service Account Key File", ".", "JSON Files (*.json)");
        if (file.isEmpty()) return;
        keyFileEdit->setText(file);
    });

    connect(deleteButton, &QPushButton::clicked, this, [this, row]() {
        removeGcsSyncTarget(row);
    });

    connect(syncButton, &QPushButton::clicked, this, [this, bucketEdit, keyFileEdit, additionalFilesEdit]() {
        GcsSyncTarget target;
        target.bucket = bucketEdit->text();
        target.keyFile = keyFileEdit->text();
        target.additionalFiles = additionalFilesEdit->text();
        bool forceSync = QApplication::keyboardModifiers() & Qt::ShiftModifier;
        syncGcsTarget(target, forceSync);
    });
}

void MainWindow::restripeGcsSyncTargets() {
    static const QString kEvenStripeStyle = "background-color: #ffffff;";
    static const QString kOddStripeStyle  = "background-color: #e3e3e3;";
    for (int i = 0; i < gcsSyncTargetWidgets.size(); ++i) {
        gcsSyncTargetWidgets[i].rowWidget->setStyleSheet((i % 2 == 0) ? kEvenStripeStyle : kOddStripeStyle);
    }
}

void MainWindow::removeGcsSyncTarget(QWidget *rowWidget) {
    for (int i = 0; i < gcsSyncTargetWidgets.size(); ++i) {
        if (gcsSyncTargetWidgets.at(i).rowWidget == rowWidget) {
            gcsSyncTargetWidgets.removeAt(i);
            break;
        }
    }
    // Same deferred-destruction reasoning as removeWarningSizeRule().
    guiForm->gcsSyncTargetsContainerLayout->removeWidget(rowWidget);
    rowWidget->deleteLater();
    restripeGcsSyncTargets();
}

void MainWindow::addOtherSyncTargetClicked() {
    addOtherSyncTarget(QString(), QString(), QString(), QString());
}

void MainWindow::addOtherSyncTarget(const QString &bucket, const QString &keyFile, const QString &localFilePath, const QString &nameRegex, bool watching) {
    QWidget *row = new QWidget(guiForm->otherSyncTargetsContainer);
    row->setAutoFillBackground(true);
    QGridLayout *rowLayout = new QGridLayout(row);
    rowLayout->setContentsMargins(4, 4, 4, 4);

    static const QString kBorderedLineEditStyle = "border: 1px solid black;";

    QLabel *bucketLabel = new QLabel("Target GCS Bucket:", row);
    QLineEdit *bucketEdit = new QLineEdit(row);
    bucketEdit->setText(bucket);
    bucketEdit->setStyleSheet(kBorderedLineEditStyle);
    QPushButton *deleteButton = new QPushButton("Delete", row);

    QLabel *keyFileLabel = new QLabel("GCS Service Key File:", row);
    QLineEdit *keyFileEdit = new QLineEdit(row);
    keyFileEdit->setText(keyFile);
    keyFileEdit->setStyleSheet(kBorderedLineEditStyle);
    QPushButton *browseKeyFileButton = new QPushButton("Browse...", row);

    QLabel *localFilePathLabel = new QLabel("Local Directory:", row);
    QLineEdit *localFilePathEdit = new QLineEdit(row);
    localFilePathEdit->setText(localFilePath);
    localFilePathEdit->setStyleSheet(kBorderedLineEditStyle);
    QPushButton *browseButtonOtherSyncTarget = new QPushButton("Browse...", row);

    QPushButton *watchSyncButton = new QPushButton(QIcon(":/images/train.png"), "Watch Directory", row);
    QLineEdit *nameRegexEdit = new QLineEdit(row);
    nameRegexEdit->setPlaceholderText("File Name Regex (only files matching regex are synced)");
    nameRegexEdit->setText(nameRegex);
    nameRegexEdit->setStyleSheet(kBorderedLineEditStyle);
    QPushButton *syncButton = new QPushButton(QIcon(":/images/refresh.png"), "Sync", row);

    rowLayout->addWidget(bucketLabel, 0, 0);
    rowLayout->addWidget(bucketEdit, 0, 1);
    rowLayout->addWidget(deleteButton, 0, 2);
    rowLayout->addWidget(keyFileLabel, 1, 0);
    rowLayout->addWidget(keyFileEdit, 1, 1);
    rowLayout->addWidget(browseKeyFileButton, 1, 2);
    rowLayout->addWidget(localFilePathLabel, 2, 0);
    rowLayout->addWidget(localFilePathEdit, 2, 1);
    rowLayout->addWidget(browseButtonOtherSyncTarget, 2, 2);
    rowLayout->addWidget(watchSyncButton, 3, 0);
    rowLayout->addWidget(nameRegexEdit, 3, 1);
    rowLayout->addWidget(syncButton, 3, 2);
    rowLayout->setColumnStretch(1, 1);

    int insertPos = guiForm->otherSyncTargetsContainerLayout->count() - 1;
    guiForm->otherSyncTargetsContainerLayout->insertWidget(insertPos, row);

    OtherSyncTargetWidgets w;
    w.rowWidget = row;
    w.bucketEdit = bucketEdit;
    w.keyFileEdit = keyFileEdit;
    w.localFilePathEdit = localFilePathEdit;
    w.nameRegexEdit = nameRegexEdit;
    w.syncButton = syncButton;
    otherSyncTargetWidgets.append(w);
    restripeOtherSyncTargets();

    connect(deleteButton, &QPushButton::clicked, this, [this, row]() {
        removeOtherSyncTarget(row);
    });

    connect(browseKeyFileButton, &QPushButton::clicked, this, [this, keyFileEdit]() {
        QString file = QFileDialog::getOpenFileName(this, "Select GCS Service Account Key File", ".", "JSON Files (*.json)");
        if (file.isEmpty()) return;
        keyFileEdit->setText(file);
    });

    connect(browseButtonOtherSyncTarget, &QPushButton::clicked, this, [this, localFilePathEdit]() {
        QString dir = QFileDialog::getExistingDirectory(this, "Select Local Directory");
        if (dir.isEmpty()) return;
        localFilePathEdit->setText(dir);
    });

    connect(syncButton, &QPushButton::clicked, this, [this, bucketEdit, keyFileEdit, localFilePathEdit, nameRegexEdit]() {
        OtherSyncTarget target;
        target.bucket = bucketEdit->text();
        target.keyFile = keyFileEdit->text();
        target.localDirectory = localFilePathEdit->text();
        target.nameRegex = nameRegexEdit->text();
        bool forceSync = QApplication::keyboardModifiers() & Qt::ShiftModifier;
        syncOtherTarget(target, forceSync);
    });

    watchSyncButton->setCheckable(true);
    watchSyncButton->setStyleSheet("QPushButton:checked { background-color: #3399ff; }");
    connect(watchSyncButton, &QPushButton::toggled, this, [this, row](bool checked) {
        if (checked) startOtherSyncWatch(row); else stopOtherSyncWatch(row);
    });
    if (watching) watchSyncButton->setChecked(true);

    // Always disable watching on bucket or directory changes for safety
    connect(bucketEdit, &QLineEdit::textChanged, this, [watchSyncButton]() {
        watchSyncButton->setChecked(false);
    });
    connect(localFilePathEdit, &QLineEdit::textChanged, this, [watchSyncButton]() {
        watchSyncButton->setChecked(false);
    });
}

void MainWindow::restripeOtherSyncTargets() {
    static const QString kEvenStripeStyle = "background-color: #ffffff;";
    static const QString kOddStripeStyle  = "background-color: #e3e3e3;";
    for (int i = 0; i < otherSyncTargetWidgets.size(); ++i) {
        otherSyncTargetWidgets[i].rowWidget->setStyleSheet((i % 2 == 0) ? kEvenStripeStyle : kOddStripeStyle);
    }
}

void MainWindow::removeOtherSyncTarget(QWidget *rowWidget) {
    for (int i = 0; i < otherSyncTargetWidgets.size(); ++i) {
        if (otherSyncTargetWidgets.at(i).rowWidget == rowWidget) {
            if (otherSyncTargetWidgets.at(i).watchTimerId) {
                this->killTimer(otherSyncTargetWidgets.at(i).watchTimerId);
            }
            otherSyncTargetWidgets.removeAt(i);
            break;
        }
    }
    guiForm->otherSyncTargetsContainerLayout->removeWidget(rowWidget);
    rowWidget->deleteLater();
    restripeOtherSyncTargets();
}

void MainWindow::startOtherSyncWatch(QWidget *rowWidget) {
    for (int i = 0; i < otherSyncTargetWidgets.size(); ++i) {
        if (otherSyncTargetWidgets[i].rowWidget != rowWidget) continue;
        if (otherSyncTargetWidgets[i].watchTimerId) return;
        int timeoutMin = guiForm->monitorTimeout->value();
        if (timeoutMin <= 0) return;
        otherSyncTargetWidgets[i].watchTimerId = this->startTimer(timeoutMin * 1000);
        return;
    }
}

void MainWindow::stopOtherSyncWatch(QWidget *rowWidget) {
    for (int i = 0; i < otherSyncTargetWidgets.size(); ++i) {
        if (otherSyncTargetWidgets[i].rowWidget != rowWidget) continue;
        if (otherSyncTargetWidgets[i].watchTimerId) {
            this->killTimer(otherSyncTargetWidgets[i].watchTimerId);
            otherSyncTargetWidgets[i].watchTimerId = 0;
        }
        return;
    }
}

void MainWindow::scanOtherSyncTarget(QWidget *rowWidget) {
    for (int i = 0; i < otherSyncTargetWidgets.size(); ++i) {
        if (otherSyncTargetWidgets[i].rowWidget != rowWidget) continue;

        OtherSyncTargetWidgets &w = otherSyncTargetWidgets[i];
        OtherSyncTarget target;
        target.bucket = w.bucketEdit->text();
        target.keyFile = w.keyFileEdit->text();
        target.localDirectory = w.localFilePathEdit->text();
        target.nameRegex = w.nameRegexEdit->text();

        int minFileSize = guiForm->minimumsFileSize->value();
        int waitTime = guiForm->converter_waitTime->value() * 60;
        QDateTime now = QDateTime::currentDateTime();
        QRegularExpression nameRegex(target.nameRegex);

        QDirIterator it(target.localDirectory, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            QString filePath = it.next();
            QString fileName = QFileInfo(filePath).fileName();
            if (!target.nameRegex.isEmpty() && !nameRegex.match(fileName).hasMatch()) continue;

            qint64 currentSize = QFileInfo(filePath).size();
            WatchedFileState &state = w.watchedFiles[filePath];
            if (state.lastSize == -1) {
                state.firstDetected = now;
                state.lastSizeChangeTime = now;
                state.lastSize = currentSize;
                state.lastUploadedSize = lookupOtherSyncUpload(target.bucket, filePath);
            } else if (currentSize != state.lastSize) {
                state.lastSize = currentSize;
                state.lastSizeChangeTime = now;
            }

            if (currentSize <= minFileSize) continue;
            if (state.firstDetected.secsTo(now) <= waitTime) continue;
            if (state.lastSizeChangeTime.secsTo(now) <= waitTime) continue;
            if (state.lastUploadedSize == currentSize) continue;
            if (state.uploadInFlight) continue;
            state.uploadInFlight = true;

            QString objectPath = QDir(target.localDirectory).relativeFilePath(filePath);
            uploadFileToOtherTarget(target, filePath, objectPath, [this, rowWidget, filePath, currentSize, target](bool success) {
                for (int j = 0; j < otherSyncTargetWidgets.size(); ++j) {
                    if (otherSyncTargetWidgets[j].rowWidget != rowWidget) continue;
                    otherSyncTargetWidgets[j].watchedFiles[filePath].uploadInFlight = false;
                    if (success) otherSyncTargetWidgets[j].watchedFiles[filePath].lastUploadedSize = currentSize;
                    break;
                }
                if (success) recordOtherSyncUpload(target.bucket, target.localDirectory, filePath, currentSize);
            });
        }
        return;
    }
}

void MainWindow::makeBackupCopy(QString file) {

	QFileInfo sourceFileInfo(file);
	QString   sourceFileDir =  sourceFileInfo.absolutePath();
	QString   sourceFileName = sourceFileInfo.fileName();
        setStatus("\n\n\nProcessing \"" + sourceFileName + "\"");

	//source file is no longer available
	if(! sourceFileInfo.exists()) {
	    setStatus("Source file \"" + file + "\" no longer exists -- skipping (it may have been renamed, moved, or removed since being queued)");
	    return;
	}

	// The size-warning check moved to after a *successful* conversion (see
	// below) -- checking here, before conversion even runs, meant a file
	// caught mid-acquisition (still growing, not actually small) could read
	// as undersized and trigger a false warning, exactly when the file was
	// least likely to convert successfully anyway.

	QString   destFile = file;
	destFile.replace(sourceFolder,destFolder);
        QFileInfo destFileInfo(destFile);
        QString   destFileDir =  destFileInfo.absolutePath();
        QString   destFileName(destFileDir + "/" + sourceFileName);
        QString destFileFormat = guiForm->destFileFormatBox->currentText();
        QString	  convertedFileName = destFile;
        convertedFileName.replace(QRegularExpression("\\." + QRegularExpression::escape(extension) + "$", QRegularExpression::CaseInsensitiveOption), "." + destFileFormat);

        setStatus("Source=\""+sourceFolder+"\"");
        setStatus("Dest=\""+destFolder+"\"");
        setStatus("Dest Dir=\"" + destFileDir + "\"");
        setStatus("Source Dir=\"" + sourceFileDir + "\"");
        setStatus("Source File=\"" + sourceFileName + "\"");
        setStatus("Destination File=\"" + destFileName + "\"");


	if (destFile == file) {	//path is identical..
		setStatus("Dest and Source Path are identical.. copy failed");
	}


	//create destination path
	QDir destPath(destFileDir);
	if (! destPath.exists()) {
		bool ok = destPath.mkpath(destFileDir);
		if( !ok ){
			setStatus("Failed to make path=\"" + destFolder + "\"");
			return;
		}
	}

	//copy file if it doesn't exists, size changed, or modification time changed
        bool makeFileCopy = guiForm->makeCopyCheckBox->isChecked();
        if (makeFileCopy) {
            if(! destFileInfo.exists() ||
               destFileInfo.lastModified() != sourceFileInfo.lastModified() ||
               effectiveFileSize(destFileInfo) != effectiveFileSize(sourceFileInfo) )
            {
                setStatus("Making file copy");
                if (sourceFileInfo.isDir()) {
                    copyRecursively(file, destFileName);
                } else {
                    QFile::copy(file, destFileName);
                }
         }}

        //convert file
        if (destPath.exists()) {
                setStatus("Running conversion");

                // QString::replace() mutates in place, so file/convertedFileName/
                // destFileDir below become backslash-mangled Windows-style paths
                // for the converter's command line. Capture the real filesystem
                // path of the converted output, and of the source file itself,
                // *before* that mutation: the former is what needs to be handed
                // to gsutil for the GCS upload, and the latter is what
                // markFileConverted() needs to match the DB's filename column
                // (always forward-slash, per QFileInfo::absoluteFilePath()) --
                // passing it the backslash-mangled form means its UPDATE's WHERE
                // clause never matches any row, so fileConverted (and fileSize)
                // never actually get persisted and the file looks never-converted
                // forever, on every platform, not just Windows.
                QString localConvertedFile = convertedFileName;
                QString sourceFilePath = file;

                QString infile = file.replace("\057", "\\"); // # not "\/"
                QString outfile = convertedFileName.replace("\057","\\");
                QString outputdir = destFileDir.replace("\057","\\");


                if (convertCommand.contains("msconvert",Qt::CaseInsensitive)) {
                        outfile = outputdir;
                }

                QString command = convertCommand.arg(infile,outfile);

                guiForm->convertButton->setText("Stop");
                enqueueCommand(new CommandJob(command, CommandJob::CONVERSION), [this, sourceFilePath, localConvertedFile](bool success) {
                    bool conversionStillRunning = false;
                    foreach (MzWatcherBackgroundJob *job, outstandingJobs) {
                        if (job->type() == MzWatcherBackgroundJob::CONVERSION) { conversionStillRunning = true; break; }
                    }
                    if (!conversionStillRunning) guiForm->convertButton->setText("Convert");

                    if (success) {
                        markFileConverted(sourceFilePath);
                        uploadConvertedFileToGcs(sourceFilePath, localConvertedFile);

                        // Only now, after a confirmed-successful conversion, do we
                        // trust the source file's size enough to decide whether
                        // it's suspiciously small. A failed conversion is the
                        // common symptom of having caught a file still mid-
                        // acquisition (msconvert can't parse an incomplete raw
                        // file) -- checking size before that point risked reading
                        // a partial file and sending a false warning for a file
                        // that was never actually finished at that size.
                        QFileInfo finishedSourceInfo(sourceFilePath);
                        checkAndSendSizeWarning(finishedSourceInfo);
                    } else {
                        setStatus("Conversion failed for \"" + sourceFilePath + "\" -- not marking as converted; will retry automatically once it looks stable again.");
                    }
                });
        }

	//refresh destination file information
	destFileInfo = QFileInfo(destFile);
}

void MainWindow::processFile(QString file) {
	if (checkParameters() == 0) return;

        makeBackupCopy(file);

}


void MainWindow::getFileList(const QString &fromDir) {
    //	qDebug() << "getFileList() " << fromDir;
    QDir d(fromDir);
    if(!d.exists()) return;	//directory doesn't exists

    //check if directory has already been processed
    QFileInfo dirInfo(fromDir);
    if(directoryList.contains(dirInfo.absoluteFilePath()) == true ) return;
    directoryList.insert(dirInfo.absoluteFilePath());

    QStringList filters;
    QFileInfoList list = d.entryInfoList( filters,
                                          QDir::Files | QDir::Dirs | QDir::NoSymLinks  | QDir::Readable,
                                          QDir::Name | QDir::DirsFirst | QDir::IgnoreCase);
    if (list.size() == 0) return;

    int fileCount=0;
    foreach (QFileInfo fi, list ) {
        fileCount++;
        if(fileCount % 10==0) { QApplication::processEvents(); }
        if (fi.fileName() == "." || fi.fileName() == ".." ) continue;

        if (isConvertibleMatch(fi.fileName(), extension)) {
            // Leaf match: either a plain file or an Agilent .d-style
            // directory bundle whose name ends in the configured extension.
            // Either way this is a convertible unit, not a folder to walk
            // into further (R1).
            QString absfilepath=fi.absoluteFilePath();
            qint64 fsize = effectiveFileSize(fi);
            QDateTime now = QDateTime::currentDateTime();

            // Recorded every scan, not just at first detection: this is what
            // lets processChangedFiles() tell "stable for the full wait
            // period, as continuously re-verified" from "merely happened to
            // look unchanged between two particular polls" -- a bursty
            // writer (data flushed to disk every few minutes rather than
            // continuously) can coincidentally show no growth across one
            // polling gap while still very much mid-acquisition.
            if (!fileList.contains(absfilepath) || fileList.value(absfilepath) != fsize) {
                lastSizeChangeTimes[absfilepath] = now;
            }

            fileList[absfilepath]=fsize;

            if((now.daysTo(fi.lastModified()))*-1 < maxDayDiff ){
                if(!fileList.contains(absfilepath) || !dbFiles.contains(absfilepath)) {
                    insertFileInfo(absfilepath);
                }
            }
        } else if (fi.isDir() && ! directoryList.contains(fi.absoluteFilePath()) ) {
            //qDebug() << "Dir=" << fi.absoluteFilePath();
            getFileList(fi.absoluteFilePath()); //recurse
        }
    }
}

void MainWindow::readSettings() {
          settings = new QSettings("mzWatch", "mzWatch Settings");

         if (! settings || settings->status() != QSettings::NoError ) {
             return;
         }

	 QPoint pos = settings->value("pos", QPoint(200, 200)).toPoint();
	 QSize size = settings->value("size", QSize(1000, 400)).toSize();
	 resize(size);
	 move(pos);

	 if( ! settings->contains("extension") ) {
	     if( settings->contains(kLegacyExtensionSettingsKey) ) {
	         // One-time migration: carry an existing user's saved value
	         // forward under the corrected key name instead of resetting
	         // it to the default (R4).
	         settings->setValue("extension", settings->value(kLegacyExtensionSettingsKey));
	         settings->remove(kLegacyExtensionSettingsKey);
	     } else {
	         settings->setValue("extension",QString("wiff"));
	     }
	 }

	 if( ! settings->contains("sourceFolder") )
			 settings->setValue("sourceFolder",QString("C:/Analyst Data/Projects/Metabolomics/"));

	 if( ! settings->contains("destFolder") )
			 settings->setValue("destFolder",QString("Y:/Metabolomics/Data/"));

	 // Issue 858: "if not contains" alone only ever seeds a brand-new
	 // settings file -- anyone who already launched an earlier build has
	 // convertCommand already persisted with the old factory default, so
	 // changing the string literal here has no effect for them. Migrate
	 // forward only when the saved value still matches the *old* factory
	 // default exactly, so a deliberately customized command is left alone.
	 static const QString kOldDefaultConvertCommand = QString("mzWiff.exe --mzXML \"%1\" \"%2\" ");
	 static const QString kDefaultConvertCommand = QString("\"msconvert.exe\" --32 --filter \"peakPicking true [1,2]\" --mzML \"%1\" -o \"%2\"");
	 if( ! settings->contains("convertCommand") ) {
			 settings->setValue("convertCommand", kDefaultConvertCommand);
	 } else if( settings->value("convertCommand").toString() == kOldDefaultConvertCommand ) {
			 settings->setValue("convertCommand", kDefaultConvertCommand);
	 }

         if( ! settings->contains("monitorTimeout") )
                         settings->setValue("monitorTimeout", 60);

         if( ! settings->contains("processingThreads") )
                         settings->setValue("processingThreads", 3);


	 if( ! settings->contains("maxDayDiff") )
			 settings->setValue("maxDayDiff", 5);

         if( ! settings->contains("watchButtonState") )
                         settings->setValue("watchButtonState", false);

         if( ! settings->contains("automaticWarningsEnabled") )
                         settings->setValue("automaticWarningsEnabled", true);

         // See the warningComputerNameWasUnset comment at its declaration --
         // this flag must be captured *before* the default is seeded below,
         // since afterward "contains" is true forever and the distinction
         // between "never set" and "set to empty" would be lost.
         warningComputerNameWasUnset = ! settings->contains("warningComputerName");
         if( warningComputerNameWasUnset )
                         settings->setValue("warningComputerName", QString(""));

         if( ! settings->contains("warningEmailAddresses") )
                         settings->setValue("warningEmailAddresses", QString(""));

         if( ! settings->contains("mailerConfigFile") )
                         settings->setValue("mailerConfigFile", QString(""));


 }

 void MainWindow::writeSettings() {
	 settings->setValue("pos", pos());
	 settings->setValue("size", size());
	 settings->setValue("geometry", saveGeometry());
	 settings->setValue("extension",extension);
	 settings->setValue("sourceFolder", sourceFolder);
	 settings->setValue("destFolder", destFolder);
	 settings->setValue("convertCommand", convertCommand);
	 settings->setValue("maxDayDiff", maxDayDiff);
         settings->setValue("monitorTimeout", guiForm->monitorTimeout->value());
         settings->setValue("converter_waitTime", guiForm->converter_waitTime->value());
         settings->setValue("minimumsFileSize", guiForm->minimumsFileSize->value());
         settings->setValue("destFileFormat", guiForm->destFileFormatBox->currentText());
         settings->setValue("makeCopyChecked", guiForm->makeCopyCheckBox->isChecked());
         settings->setValue("processingThreads", guiForm->processingThreadsSpinBox->value());
         settings->setValue("watchButtonState", guiForm->watchButton->isChecked());

         settings->setValue("automaticWarningsEnabled", guiForm->automaticWarningsCheckBox->isChecked());
         settings->setValue("warningComputerName", warningComputerName);
         settings->setValue("warningEmailAddresses", warningEmailAddresses);
         settings->setValue("mailerConfigFile", mailerConfigFile);

         settings->beginWriteArray("warningSizeRules");
         for (int i = 0; i < warningSizeRuleWidgets.size(); ++i) {
             settings->setArrayIndex(i);
             settings->setValue("regex", warningSizeRuleWidgets[i].regexEdit->text());
             settings->setValue("threshold", warningSizeRuleWidgets[i].thresholdSpinBox->value());
             settings->setValue("unit", warningSizeRuleWidgets[i].unitBox->currentText());
         }
         settings->endArray();

         settings->beginWriteArray("gcsSyncTargets");
         for (int i = 0; i < gcsSyncTargetWidgets.size(); ++i) {
             settings->setArrayIndex(i);
             settings->setValue("bucket", gcsSyncTargetWidgets[i].bucketEdit->text());
             settings->setValue("keyFile", gcsSyncTargetWidgets[i].keyFileEdit->text());
             settings->setValue("additionalFiles", gcsSyncTargetWidgets[i].additionalFilesEdit->text());
         }
         settings->endArray();

         settings->beginWriteArray("otherSyncTargets");
         for (int i = 0; i < otherSyncTargetWidgets.size(); ++i) {
             settings->setArrayIndex(i);
             settings->setValue("bucket", otherSyncTargetWidgets[i].bucketEdit->text());
             settings->setValue("keyFile", otherSyncTargetWidgets[i].keyFileEdit->text());
             settings->setValue("localFilePath", otherSyncTargetWidgets[i].localFilePathEdit->text());
             settings->setValue("nameRegex", otherSyncTargetWidgets[i].nameRegexEdit->text());
             settings->setValue("watching", otherSyncTargetWidgets[i].watchTimerId != 0);
         }
         settings->endArray();
         // Once the array has been written at least once, drop the legacy
         // scalar keys -- otherwise the one-time migration in the
         // constructor would re-add a row from them even after the user
         // deliberately deleted every configured sync target.
         settings->remove("gcs_key_file");
         settings->remove("target_bucket");

	 qDebug() << "Settings saved to " << settings->fileName();
 }

 void MainWindow::clearTables() {
     QSqlQuery query(DB);
     bool ok = query.exec("delete from datafiles");
     if(!ok) setStatus(query.lastError().text());
     query.clear();

     bool otherFileSyncOk = query.exec("delete from other_file_sync");
     if(!otherFileSyncOk) setStatus(query.lastError().text());
     query.clear();

     bool convertedFileSyncOk = query.exec("delete from converted_file_sync");
     if(!convertedFileSyncOk) setStatus(query.lastError().text());
     query.clear();

     dbFiles.clear();
     fileList.clear();
     directoryList.clear();
     firstDetectedTimes.clear();
     lastSizeChangeTimes.clear();
     convertedFiles.clear();
     // Otherwise a row's own in-memory cache of "already uploaded at this size" would still
     // skip re-uploads even though the persisted record backing that decision is now gone.
     for (int i = 0; i < otherSyncTargetWidgets.size(); ++i) {
         otherSyncTargetWidgets[i].watchedFiles.clear();
     }
     showDataFilesTable();
 }

 void MainWindow::clearLog() {
     guiForm->logWidget->clear();
     logFile.close();
     logFile.remove();
     logFile.open(QIODevice::Append | QIODevice::Text);
 }

 void MainWindow::closeEvent(QCloseEvent *event) {
         if (!outstandingJobs.isEmpty()) {
             QMessageBox::StandardButton choice = QMessageBox::question(this, "Jobs still running",
                 QString("There are %1 job(s) still running or queued (conversions, uploads, or emails). Close anyway? If you close now, these jobs will not be run.").arg(outstandingJobs.size()),
                 QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
             if (choice != QMessageBox::Yes) {
                 event->ignore();
                 return;
             }
         }

         writeSettings();
	  DB.close();
	  event->accept();
 }


 void MainWindow::createTables() {
   setStatus("Creating Tables");
   QSqlQuery query(DB);

   // Issue 858: QStandardPaths::DataLocation (and therefore the path to
   // mzWatcher.db) is derived from QCoreApplication::applicationName(),
   // which defaults to the built executable's own filename when not set
   // explicitly. Because this program's target name has changed across
   // versions, a datafiles table created by an older/differently-built copy
   // of this program can already exist on disk with a column layout this
   // build doesn't expect. "create table if not exists" silently does
   // nothing against such a table, which then makes every later prepared
   // statement fail ("Parameter count mismatch", "Unable to fetch row").
   // Detect that mismatch here and rebuild the table rather than assume
   // "if not exists" is sufficient. This table only caches which files have
   // already been scanned/converted -- not the converted files themselves --
   // so rebuilding it is safe; a Refresh repopulates it.
   static const QStringList kExpectedColumns = {"filename", "fileConverted", "fileAnalyzed", "fileSize", "modTime", "firstDetected"};

   QSqlQuery schemaCheck(DB);
   schemaCheck.exec("pragma table_info(datafiles)");
   QStringList actualColumns;
   while (schemaCheck.next()) {
       actualColumns << schemaCheck.value(1).toString(); // pragma table_info: cid,name,type,notnull,dflt_value,pk
   }
   schemaCheck.clear();

   if (!actualColumns.isEmpty() && actualColumns != kExpectedColumns) {
       setStatus("Existing datafiles table from a previous version has an incompatible layout -- rebuilding it (this only resets the conversion-tracking cache, not your converted files)");
       query.exec("drop table datafiles");
   }

   // fileSize is bigint, not int: a directory's recursive size
   // (effectiveFileSize()) routinely exceeds what a 32-bit column could
   // hold. SQLite's type affinity doesn't actually bound storage by this
   // declaration, so this is for clarity; the schema self-heal above only
   // compares column names, so this never forces a rebuild of an existing
   // "int"-declared table.
   // firstDetected: when mzWatcher itself first saw this file, independent
   // of the file's own modTime -- see firstDetectedTimes in mainWindow.h.
   bool ok = query.exec("create table if not exists datafiles(filename varchar(255), fileConverted int, fileAnalyzed int, fileSize bigint, modTime timestamp, firstDetected timestamp );");
   if(!ok) setStatus(query.lastError().text());
   query.clear();

   // Persists Other File Sync's upload history so a restart doesn't re-upload unchanged files.
   static const QStringList kExpectedOtherFileSyncColumns = {"bucket", "localDirectory", "filePath", "fileSize", "modTime", "uploadedTime"};

   QSqlQuery otherFileSyncSchemaCheck(DB);
   otherFileSyncSchemaCheck.exec("pragma table_info(other_file_sync)");
   QStringList actualOtherFileSyncColumns;
   while (otherFileSyncSchemaCheck.next()) {
       actualOtherFileSyncColumns << otherFileSyncSchemaCheck.value(1).toString();
   }
   otherFileSyncSchemaCheck.clear();

   if (!actualOtherFileSyncColumns.isEmpty() && actualOtherFileSyncColumns != kExpectedOtherFileSyncColumns) {
       setStatus("Existing other_file_sync table from a previous version has an incompatible layout -- rebuilding it (this only resets the upload-tracking cache, not your synced files)");
       query.exec("drop table other_file_sync");
   }

   bool otherFileSyncOk = query.exec("create table if not exists other_file_sync(bucket varchar(255), localDirectory varchar(255), filePath varchar(255), fileSize bigint, modTime timestamp, uploadedTime timestamp, primary key(bucket, filePath) );");
   if(!otherFileSyncOk) setStatus(query.lastError().text());
   query.clear();

   // Persists Converted File Sync's upload history, same purpose as other_file_sync but for the conversion-triggered/manual-Sync upload path.
   static const QStringList kExpectedConvertedFileSyncColumns = {"bucket", "filePath", "fileSize", "modTime", "uploadedTime"};

   QSqlQuery convertedFileSyncSchemaCheck(DB);
   convertedFileSyncSchemaCheck.exec("pragma table_info(converted_file_sync)");
   QStringList actualConvertedFileSyncColumns;
   while (convertedFileSyncSchemaCheck.next()) {
       actualConvertedFileSyncColumns << convertedFileSyncSchemaCheck.value(1).toString();
   }
   convertedFileSyncSchemaCheck.clear();

   if (!actualConvertedFileSyncColumns.isEmpty() && actualConvertedFileSyncColumns != kExpectedConvertedFileSyncColumns) {
       setStatus("Existing converted_file_sync table from a previous version has an incompatible layout -- rebuilding it (this only resets the upload-tracking cache, not your synced files)");
       query.exec("drop table converted_file_sync");
   }

   bool convertedFileSyncOk = query.exec("create table if not exists converted_file_sync(bucket varchar(255), filePath varchar(255), fileSize bigint, modTime timestamp, uploadedTime timestamp, primary key(bucket, filePath) );");
   if(!convertedFileSyncOk) setStatus(query.lastError().text());
   query.clear();
 }


 void MainWindow::insertFileInfo(QString filename) {
	QSqlQuery query(DB);
	QFileInfo fi(filename);
        QString absfilepath=fi.absoluteFilePath();
        query.prepare("insert into datafiles(filename,fileConverted,fileAnalyzed,fileSize,modTime,firstDetected) values(?,0,0,?,?,?)");
        query.addBindValue(absfilepath);
	query.addBindValue(effectiveFileSize(fi));
	query.addBindValue(fi.lastModified().toString("yyyy-MM-dd hh:mm:ss"));
	// Not fi.lastModified() -- this is when WE first noticed the file, which
	// is the only thing the "never changed since detection" fallback in
	// processChangedFiles() can trust for a directory (see firstDetectedTimes).
	query.addBindValue(QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss"));
        if(!query.exec()) setStatus("insertFileInfo: " + query.lastError().text());
	query.clear();
}

 void MainWindow::markFileConverted(QString filename) {
         QSqlQuery query(DB);
         QFileInfo fi(filename);
         QString absfilepath=fi.absoluteFilePath();

         query.prepare(tr("update datafiles set fileConverted=1, fileSize=%1 where filename=\"%2\"")
                       .arg(effectiveFileSize(fi))
                       .arg(absfilepath));
         // .arg(fi.lastModified().toString("yyyy-MM-dd hh:mm:ss")


         if(!query.exec()) setStatus("SQL ERROR: " + query.lastError().text());
         query.clear();

         // Updated immediately, not left to the next getDBFileList() refresh:
         // once converted, dbFiles[file] is rewritten above to match the
         // current size, which also makes it equal fileList[file] -- exactly
         // the condition the "never changed" fallback in processChangedFiles()
         // looks for. Without this, a just-converted file would be
         // immediately reconverted on every subsequent scan until the next
         // DB refresh caught up.
         convertedFiles.insert(absfilepath);
 }


 void MainWindow::getDBFileList() {
     QSqlQuery query(DB);
     // Explicit column list, not "select *": a positional index into "*" would
     // silently shift (and misread fileConverted/firstDetected as something
     // else) the next time a column is added to the table.
     query.prepare("select filename, fileConverted, fileSize, firstDetected from datafiles where filename like \"%" + extension + "%\"");
     if(!query.exec()) { setStatus("Error: showDataFilesTable:" + query.lastError().text()); return; }
     while (query.next()) {
         QString filename = query.value(0).toString();
         bool converted = query.value(1).toBool();
         qint64 filesize = query.value(2).toLongLong();
         QDateTime firstDetected = QDateTime::fromString(query.value(3).toString(), "yyyy-MM-dd hh:mm:ss");

         dbFiles[filename]=filesize;
         firstDetectedTimes[filename]=firstDetected;
         if (converted) convertedFiles.insert(filename);
     }
 }

 void MainWindow::showDataFilesTable() {
	 QSqlQuery query(DB);
         // Explicit column list, not "select *" -- see getDBFileList().
         query.prepare("select filename, fileConverted, fileSize, modTime, strftime('%s','now') - strftime('%s',modTime) from datafiles where filename like \"%" + extension + "%\"");
         if(!query.exec()) { setStatus("Error: showDataFilesTable:" + query.lastError().text()); return; }

         QSet<QString> currentFilenames;
	 while (query.next()) {
             QString filename = query.value(0).toString();
             qint64 filesize = query.value(2).toLongLong();
             QString modTime  = query.value(3).toString();
             int age = query.value(4).toInt();

             if (age > maxDayDiff*24*60*60) continue;
             currentFilenames.insert(filename);

             bool fileChanged = fileList.contains(filename) && fileList[filename] != filesize;
             bool converted   = query.value(1).toBool();

             QTreeWidgetItem *item = dataFileItems.value(filename);
             if (!item) {
                 item = new QTreeWidgetItem(guiForm->treeWidget);
                 dataFileItems[filename] = item;
             }
             item->setText(0, modTime);
             item->setText(1, QString::number( fileList[filename]  - filesize ));
             item->setText(2,filename);
             // fileChanged takes priority over converted, matching the old
             // sequential-overwrite order (converted painted green, then
             // unconditionally repainted yellow if also fileChanged).
             item->setBackground(0, fileChanged ? QBrush(Qt::yellow) : (converted ? QBrush(Qt::green) : QBrush()));
	 }
	 query.clear();

         // Rows no longer in the result (deleted from the DB, or aged out) are the only ones
         // actually destroyed -- everything else above was updated in place, not recreated.
         for (auto it = dataFileItems.begin(); it != dataFileItems.end(); ) {
             if (currentFilenames.contains(it.key())) { ++it; continue; }
             delete it.value();
             it = dataFileItems.erase(it);
         }
}
