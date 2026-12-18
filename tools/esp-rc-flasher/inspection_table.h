#pragma once
#include "protocol.h"
#include <QTableView>
#include <QHeaderView>
#include <QAbstractTableModel>
#include <QDesktopServices>
#include <QUrl>
#include <QDialog>
#include <QDir>
#include <QVBoxLayout>
#include <QLineEdit>
#include <QStandardItemModel>
#include <QMessageBox>
#include <QSortFilterProxyModel>

class InspectionModel final : public QAbstractTableModel {
    QJsonArray rows;
public:
    using QAbstractTableModel::QAbstractTableModel;
    int rowCount(const QModelIndex &p={}) const override {return p.isValid()?0:rows.size();}
    int columnCount(const QModelIndex &p={}) const override {return p.isValid()?0:3;}
    QVariant headerData(int i,Qt::Orientation o,int role) const override {
        if (role!=Qt::DisplayRole || o!=Qt::Horizontal) return {};
        return QStringList{"Статус","Название","Описание"}.value(i);
    }
    QVariant data(const QModelIndex &idx,int role) const override {
        if (!idx.isValid()) return {};
        auto r=rows[idx.row()].toObject();
        auto s=r["status"].toString();
        if (role==Qt::DisplayRole) {
            if (idx.column()==0) return otk::statusText(s);
            return r[idx.column()==1 ? "title":"description"].toString();
        }
        if (role==Qt::ToolTipRole)
            return QString("%1 · %2\nКритерий — %3\n%4\n%5 мс · попыток %6 · SDK %7")
                .arg(r["stepId"].toString(),r["title"].toString(),r["expected"].toString(),r["description"].toString())
                .arg(r["durationMs"].toInt()).arg(r["attempts"].toInt()).arg(r["sdkCode"].toInt());
        if (role==Qt::ForegroundRole && !idx.column())
            return QColor(s=="PASS" ? "#087554" : s=="REVIEW" ? "#945500" :
                   s=="INCOMPLETE" || s=="FAIL" ? "#b72f36" : s=="WAIT" || s=="BLOCKED" ? "#607086":"#1559ae");
        if (role==Qt::BackgroundRole && (s=="RUN" || s=="ACTION")) return QColor("#dbebff");
        if (role==Qt::FontRole && first(idx.row())) {QFont font; font.setBold(true);return font;}
        return {};
    }
    bool first(int i) const {
        return !i || group(i)!=group(i-1);
    }
    QString group(int i) const {return rows[i].toObject()["group"].toString();}
    int update(QJsonArray steps) {
        if (rows.size()!=steps.size()) {
            beginResetModel(); rows=steps; endResetModel();
        } else {
            rows=steps;
            if (rows.size()) emit dataChanged(index(0,0),index(rows.size()-1,2));
        }
        for (int i=0;i<rows.size();i++) {
            auto s=rows[i].toObject().value("status").toString();
            if (s=="ACTION" || s=="RUN") return i;
        }
        return -1;
    }
    void legacy(int i,QString state,QString text) {
        auto row=rows[i].toObject();
        row["description"]=text;
        row["status"]=state=="OK" ? "PASS":state;
        rows[i]=row;
        emit dataChanged(index(i,0),index(i,2));
    }
};

inline void showHistory(QWidget *parent,QString path) {
    QDialog dialog(parent);
    dialog.setWindowTitle("ОТК · история проверок");
    dialog.resize(970,480);
    auto layout=new QVBoxLayout(&dialog);
    auto search=new QLineEdit;
    search->setPlaceholderText("Серийный номер, Chip ID, партия, оператор, дата или результат");
    layout->addWidget(search);
    auto view=new QTableView;
    layout->addWidget(view);
    QStandardItemModel model;
    model.setHorizontalHeaderLabels({"Дата UTC","Серийный номер","Chip ID","Партия","Оператор","Результат"});
    QDir dir(path+"/runs");
    for (auto name:dir.entryList(QDir::Dirs|QDir::NoDotAndDotDot,QDir::Time)) {
        auto base=dir.filePath(name);
        try {
            auto obj=otk::loadObject(base+"/report.json");
            QList<QStandardItem*> items;
            for (auto key:{"started","serial","chip","batch","operator","conclusion"})
                items<<new QStandardItem(obj[key].toString());
            items.first()->setData(base);
            model.appendRow(items);
        } catch (...) {continue;}
    }
    QSortFilterProxyModel proxy;
    proxy.setSourceModel(&model);
    proxy.setFilterKeyColumn(-1);
    proxy.setFilterCaseSensitivity(Qt::CaseInsensitive);
    view->setModel(&proxy);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    QObject::connect(search,&QLineEdit::textChanged,&proxy,&QSortFilterProxyModel::setFilterFixedString);
    QObject::connect(view,&QTableView::doubleClicked,&dialog,[&](QModelIndex idx){
        auto base=model.item(proxy.mapToSource(idx).row())->data().toString();
        try {
            if (!QFile::exists(base+"/report.pdf")) otk::writePdf(base+"/report.pdf",otk::loadObject(base+"/report.json"));
            QDesktopServices::openUrl(QUrl::fromLocalFile(base+"/report.pdf"));
        } catch (const std::exception &e) {QMessageBox::warning(&dialog,"PDF",QString::fromUtf8(e.what()));}
    });
    dialog.exec();
}
