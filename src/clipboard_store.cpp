#include "preferences.hpp"
#include "clipboard.hpp"
#include "network.h"
#include <optional>
#include <atomic>
namespace lb::clipboard {
namespace {
int64_t now() { FILETIME time;GetSystemTimeAsFileTime(&time);return int64_t(((uint64_t(time.dwHighDateTime)<<32)|time.dwLowDateTime)/10000); }
int64_t scalar(sql::Database &database,char const* query) { sql::Statement statement(database,query);return statement.next()?statement.integer(0):0; }
}
Store::Store(std::filesystem::path const& path):database_(path) {
    database_.exec("CREATE TABLE IF NOT EXISTS clipboard(id INTEGER PRIMARY KEY,kind INTEGER NOT NULL,text TEXT NOT NULL,payload BLOB NOT NULL,digest TEXT NOT NULL UNIQUE,created INTEGER NOT NULL,pinned INTEGER NOT NULL DEFAULT 0);CREATE INDEX IF NOT EXISTS clip_order ON clipboard(pinned,created)");
}
namespace {std::atomic_int pinnedCount{-1},storedBytes{},storedCount{};}
void Store::update_usage(){
    sql::Statement stats(database_,"SELECT COUNT(*),COALESCE(SUM(pinned),0),COALESCE(SUM(length(payload)+length(CAST(text AS BLOB))),0) FROM clipboard");
    if(stats.next()){storedCount=int(stats.integer(0));storedBytes=int(stats.integer(2));pinnedCount=int(stats.integer(1));}
}
int usage(int* total,int* bytes){
    *total=storedCount.load();*bytes=storedBytes.load();return pinnedCount.load();
}
void Store::prune(){
    if(!lb::prefs::ready())return;
    int days=lb::prefs::number("clipDays",0,0,365);
    if(days){sql::Statement old(database_,"DELETE FROM clipboard WHERE pinned=0 AND created<?");old.bind(1,int64_t(now()-int64_t(days)*86400000));old.next();}
    sql::Statement excess(database_,"DELETE FROM clipboard WHERE pinned=0 AND id NOT IN(SELECT id FROM clipboard ORDER BY pinned DESC,created DESC,id DESC LIMIT ?)");
    excess.bind(1,int64_t(lb::prefs::number("clipCount",80,10,500)));excess.next();
}
bool Store::add(Item const& item) {
    if(item.kind!=0&&item.kind!=1) return false;if(item.kind&&item.image.size()>LB_CLIPBOARD_IMAGE_BYTES) return false;auto bytes=item.kind?item.image:std::vector<BYTE>{};if(!item.kind) { auto text=sql::utf8(item.text);bytes.assign(text.begin(),text.end()); }
    if(bytes.empty()||(!item.kind&&bytes.size()>5*1024*1024)) return false;bytes.insert(bytes.begin(),BYTE(item.kind));wchar_t digest[65];if(!hash_memory(bytes.data(),bytes.size(),L"SHA256",digest,65)) throw std::runtime_error("Clipboard digest failed");
    sql::Transaction transaction(database_);
    { sql::Statement insert(database_,"INSERT OR IGNORE INTO clipboard(kind,text,payload,digest,created) VALUES(?,?,?,?,?)");insert.bind(1,int64_t(item.kind));insert.bind(2,item.text);insert.bind(3,item.image);insert.bind(4,std::wstring(digest));insert.bind(5,now());insert.next(); }
    { sql::Statement update(database_,"UPDATE clipboard SET created=? WHERE digest=?");update.bind(1,now());update.bind(2,std::wstring(digest));update.next(); }
    prune();
    while(scalar(database_,"SELECT COALESCE(SUM(length(payload)+length(CAST(text AS BLOB))),0) FROM clipboard")>32*1024*1024) {
        if(!scalar(database_,"SELECT COUNT(*) FROM clipboard WHERE pinned=0")) break;
        database_.exec("DELETE FROM clipboard WHERE id=(SELECT id FROM clipboard WHERE pinned=0 ORDER BY created,id LIMIT 1)");
    }
    // Pinned entries can fill the budget. Roll this insertion and its evictions
    // back together if the new entry itself could not be retained.
    sql::Statement kept(database_,"SELECT 1 FROM clipboard WHERE digest=?");
    kept.bind(1,std::wstring(digest));if(!kept.next()) return false;
    transaction.commit();return true;
}
std::vector<Item> Store::list(std::wstring const& query) {
    prune();
    sql::Statement statement(database_,"SELECT id,kind,substr(text,1,320),created,pinned FROM clipboard WHERE text LIKE ? ESCAPE '\\' ORDER BY pinned DESC,created DESC,id DESC LIMIT 500");std::wstring pattern=L"%";for(wchar_t ch:query.substr(0,512)) { if(ch==L'%'||ch==L'_'||ch==L'\\') pattern+=L'\\';pattern+=ch; }pattern+=L'%';statement.bind(1,pattern);std::vector<Item> rows;
    while(statement.next()) { Item item;item.id=statement.integer(0);item.kind=int(statement.integer(1));item.text=statement.text(2);item.created=statement.integer(3);item.pinned=statement.integer(4)!=0;rows.push_back(std::move(item)); }return rows;
}
std::optional<Item> Store::get(int64_t id) {
    sql::Statement statement(database_,"SELECT id,kind,text,created,pinned,payload FROM clipboard WHERE id=?");statement.bind(1,id);if(!statement.next()) return {};Item item;item.id=statement.integer(0);item.kind=int(statement.integer(1));item.text=statement.text(2);item.created=statement.integer(3);item.pinned=statement.integer(4)!=0;item.image=statement.blob(5);return item;
}
void Store::toggle_pin(int64_t id) {
    sql::Transaction transaction(database_);auto item=get(id);if(!item) return;
    if(!item->pinned&&scalar(database_,"SELECT COUNT(*) FROM clipboard WHERE pinned=1")>=20) throw std::runtime_error("Up to 20 pinned clipboard entries are allowed");
    sql::Statement statement(database_,"UPDATE clipboard SET pinned=1-pinned WHERE id=?");statement.bind(1,id);statement.next();transaction.commit();
}
void Store::remove(int64_t id) { sql::Statement statement(database_,"DELETE FROM clipboard WHERE id=?");statement.bind(1,id);statement.next(); }
void Store::clear_selection(std::vector<std::pair<int64_t,int64_t>> const& keys){
    // Limit a confirmation to that exact snapshot, even if the worker is busy.
    sql::Transaction tx(database_);
    for(auto [id,created]:keys){
        sql::Statement del(database_,"DELETE FROM clipboard WHERE pinned=0 AND id=? AND created=?");
        del.bind(1,id);del.bind(2,created);del.next();
    }
    tx.commit();
}
void Store::clear() { database_.exec("DELETE FROM clipboard WHERE pinned=0"); }
bool tests(std::filesystem::path const& path) {
    try {
        Store store(path);store.clear();Item text;text.text=L"中文 clipboard unique text";if(!store.add(text)||!store.add(text)||store.list(L"clipboard").size()!=1) return false;
        auto items=store.list(L"");auto id=items[0].id;store.toggle_pin(id);for(int n=0;n<100;++n) { Item item;item.text=L"entry "+std::to_wstring(n);if(!store.add(item)) return false; }
        if(store.list(L"").size()!=80||!store.get(id)||!store.get(id)->pinned) return false;
        auto matches=store.list(L"entry 99");if(matches.size()!=1)return false;
        store.clear_selection({{matches.front().id,matches.front().created+1}});
        if(store.list(L"").size()!=80)return false;
        store.clear_selection({{matches.front().id,matches.front().created},{id,store.get(id)->created}});
        if(store.list(L"").size()!=79||!store.list(L"entry 99").empty()||!store.get(id))return false;
        store.clear();if(store.list(L"").size()!=1) return false;
        store.toggle_pin(id);store.remove(id);if(!store.list(L"").empty()) return false;Item large;large.image.resize(5*1024*1024+1);large.kind=1;large.text=L"image";if(!store.add(large))return false;large.image.resize(LB_CLIPBOARD_IMAGE_BYTES+1);return !store.add(large);
    }catch(...) { return false; }
}
}
