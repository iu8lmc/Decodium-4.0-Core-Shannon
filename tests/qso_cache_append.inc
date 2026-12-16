// Use the real parser, cache worker, queued completion and synchronous builder.
static int runAppendTests(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    DecodiumBridge b;
    b.path = dir.filePath("log.adi");
    b.m_grid = " jm75 ";
    auto require = [](bool ok, const char* label) {
        if (!ok) {
            std::cerr << "Failed " << label << '\n';
            std::exit(1);
        }
    };
    require(dir.isValid(), "temporary directory");

    auto write = [&](const QByteArray& data) {
        QFile file(b.path);
        require(file.open(QIODevice::Append | QIODevice::Text), "open test log");
        require(file.write(data) == data.size() && file.flush(), "write test log");
    };
    auto append = [&](const QByteArray& data, QByteArray claimed = {}) {
        QFileInfo const previous(b.path);
        auto const modified = previous.lastModified();
        auto const size = previous.size();
        write(data);
        b.startLogCacheWarmup(b.path, modified, size, claimed.isEmpty() ? data : claimed);
    };
    auto* all = b.createQsoListModel(&b);
    auto* selected = b.createQsoListModel(&b);
    require(all && selected && all != selected, "independent views");
    int notifications = 0;
    auto compare = [&](const char* label, int expectedExtensions) {
        QElapsedTimer timer;
        timer.start();
        while (b.notifications == notifications && timer.elapsed() < 5000) {
            app.processEvents();
            QThread::msleep(1);
        }
        require(b.notifications == ++notifications, "one completion");
        const auto reference = buildQsoLogSnapshot(b.path, b.m_grid);
        require(b.m_qsoSearchCacheReady && !b.m_qsoSearchWarmupInProgress, "published cache");
        require(b.getQsoStats() == reference.stats, label);
        require(b.refreshQsoListModel(all, "", "", "") == reference.stats, "all statistics");
        require(all->rowCount() == reference.rows.size(), "all rows");
        auto const hits = b.searchQsos("K1ABC", "", "", "", "");
        auto const hitStats = b.refreshQsoListModel(selected, "k1abc", "", "");
        require(hitStats.value("totalQsos").toInt() == hits.size(), "selection count");
        require(selected->rowCount() == hits.size(), "selected rows");
        require(all->rowCount() == reference.rows.size(), "independent filters");
        for (int i = 0; i < all->rowCount(); ++i)
            require(all->data(all->index(i, 0), Qt::UserRole).toMap() == reference.rows.at(i).toMap(b.path), label);
        for (int i = 0; i < selected->rowCount(); ++i)
            require(selected->data(selected->index(i, 0), Qt::UserRole) == hits.at(i), "visible row");
        require(!all->data(QModelIndex(), Qt::UserRole).isValid(), "invalid row");
        require(b.m_qsoSearchCacheIndex.cleanBoundary == reference.index.cleanBoundary, "end marker");
        require(b.m_qsoSearchCacheIndex.myGrid == reference.index.myGrid, "station grid");
        require(b.m_qsoSearchCacheIndex.calls == reference.index.calls, "calls");
        require(b.m_qsoSearchCacheIndex.grids == reference.index.grids, "grids");
        if (expectedExtensions >= 0) require(extensions == expectedExtensions, "unexpected update path");
        std::cout << label << '\n';
    };

    const QByteArray first = "<CALL:5>K1ABC<GRIDSQUARE:4>FN42<QSO_DATE:8>20261106<TIME_ON:6>120000<EOR>\n";
    const QByteArray older = "<CALL:5>K2ABC<GRIDSQUARE:4>FN42<QSO_DATE:8>20241106<TIME_ON:6>120000<EOR>\n";
    const QByteArray later = "<CALL:5>K3ABC<GRIDSQUARE:4>FN42<QSO_DATE:8>20261206<TIME_ON:6>120000<EOR>\n";
    write("\xef\xbb\xbfTEST\n<eoh>\n" + first);
    b.warmLogCacheAsync();
    compare("initial read", 0);
    append(older);
    compare("older record", 1);
    append(later);
    compare("newest record with equal distance", 2);
    append(first);
    compare("duplicate date and call", 3);
    append("<CALL:5>K4ABC<COMMENT:6>citt\xc3\xa0<EOR>\n");
    compare("partial fields and UTF-8", 4);
    append(older, later);
    compare("unexpected suffix of identical size", 4);
    append(first + older);
    compare("multiple records", 4);
    append("<CALL:5>K5ABC<COMMENT:99>short<EOR>\n");
    compare("truncated inside field", 4);
    append(first);
    compare("incomplete previous boundary", 4);

    b.path = dir.filePath("other.adi");
    write(first.repeated(64));
    b.warmLogCacheAsync();
    compare("different profile", 4);
    append(older);
    compare("sort with many equal dates", 5);
    b.m_grid = "JN70";
    b.warmLogCacheAsync();
    compare("station grid changed", 5);
    append(first);
    append(later);
    compare("two writes before worker completion", -1);
    append(older);
    b.invalidateQsoSearchCache();
    b.path = dir.filePath("log.adi");
    compare("profile changed before worker completion", -1);
    return 0;
}
