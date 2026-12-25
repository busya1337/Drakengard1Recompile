#include "Ps2MemoryCard.h"
#include "SaveDataParser.h"

#include <QFile>
#include <QtEndian>
#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <limits>
#include <vector>

namespace launcher {
namespace {
constexpr quint64 kImageSize = 8650752;
constexpr quint32 kMagic = 0x80000000u;
constexpr quint32 kEnd = 0xffffffffu;
constexpr quint32 kFree = 0x7fffffffu;
constexpr quint32 kGameDir = 0x8427;
constexpr quint32 kGameFile = 0x8497;
constexpr char kSignature[] = "Sony PS2 Memory Card Format";

quint16 get16(const QByteArray& b, qsizetype o) { return qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(b.constData()+o)); }
quint32 get32(const QByteArray& b, qsizetype o) { return qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(b.constData()+o)); }
void put16(QByteArray& b, qsizetype o, quint16 v) { qToLittleEndian(v,reinterpret_cast<uchar*>(b.data()+o)); }
void put32(QByteArray& b, qsizetype o, quint32 v) { qToLittleEndian(v,reinterpret_cast<uchar*>(b.data()+o)); }

struct Card {
    const QByteArray& image;
    quint32 page, pagesPerCluster, clusters, alloc, allocEnd;
    quint64 pageStride, clusterStride;
    std::array<quint32,32> ifc{};

    QByteArray absCluster(quint32 c) const {
        QByteArray out;
        out.reserve(int(page * pagesPerCluster));
        const quint64 start = quint64(c) * clusterStride;
        for (quint32 p=0; p<pagesPerCluster; ++p)
            out.append(image.constData()+start+quint64(p)*pageStride, int(page));
        return out;
    }
    QByteArray relCluster(quint32 c) const {
        if (c >= allocEnd || quint64(alloc)+c >= clusters) throw QStringLiteral("Кластер сохранения вне образа");
        return absCluster(alloc+c);
    }
    quint32 fatEntry(quint32 rel) const {
        const quint32 index=rel/65536;
        if(index>=ifc.size() || ifc[index]>=clusters) throw QStringLiteral("Таблица FAT вне образа");
        const QByteArray indirect=absCluster(ifc[index]);
        const quint32 fat=get32(indirect, qsizetype(((rel/256)%256)*4));
        if(fat>=clusters) throw QStringLiteral("Кластер FAT вне образа");
        return get32(absCluster(fat), qsizetype((rel%256)*4));
    }
    std::vector<quint32> chain(quint32 first) const {
        if(first>=allocEnd) throw QStringLiteral("Цепочка кластеров вне образа");
        std::vector<quint32> out;
        std::vector<bool> seen(allocEnd,false);
        quint32 c=first;
        for(quint32 n=0;n<allocEnd;++n) {
            if(c>=allocEnd || seen[c]) throw QStringLiteral("Повреждена цепочка FAT");
            seen[c]=true; out.push_back(c);
            const quint32 next=fatEntry(c);
            if(next==kEnd) return out;
            if((next&kMagic)==0) throw QStringLiteral("Повреждена цепочка FAT");
            c=next&~kMagic;
        }
        throw QStringLiteral("Слишком длинная цепочка FAT");
    }
    QByteArray readFile(quint32 first, quint32 size) const {
        const auto cs=chain(first);
        const quint64 capacity=quint64(cs.size())*page*pagesPerCluster;
        if(size>capacity) throw QStringLiteral("Размер файла превышает цепочку кластеров");
        QByteArray out;
        out.reserve(int(size));
        for(quint32 c:cs) out.append(relCluster(c));
        out.truncate(int(size));
        return out;
    }
    struct Entry { QString name; quint16 mode; quint32 size, cluster; };
    std::vector<Entry> entries(quint32 first) const {
        QByteArray data;
        for(quint32 c:chain(first)) data.append(relCluster(c));
        std::vector<Entry> out;
        for(qsizetype off=0;off+512<=data.size();off+=512) {
            if(!(get16(data,off)&0x8000)) continue;
            const auto nameBytes=data.mid(off+0x40,32).split('\0').first();
            out.push_back({QString::fromLatin1(nameBytes),get16(data,off),get32(data,off+4),get32(data,off+0x10)});
        }
        return out;
    }
};

void ecc(const char* data, char* out) {
    constexpr unsigned masks[]={0x55,0x33,0x0f,0x00,0xaa,0xcc,0xf0};
    unsigned column=0x77,line0=0x7f,line1=0x7f;
    for(unsigned i=0;i<128;++i) {
        const unsigned v=static_cast<unsigned char>(data[i]);
        for(unsigned bit=0;bit<7;++bit)
            column ^= (std::popcount(v&masks[bit])&1u)<<bit;
        if(std::popcount(v)&1u) { line0^=(~i)&0xffu; line1^=i; }
    }
    out[0]=char(column); out[1]=char(line0&0x7f); out[2]=char(line1&0x7f);
}
void setPage(QByteArray& image, quint32 pageNo, const QByteArray& data) {
    const qsizetype off=qsizetype(pageNo)*528;
    std::copy(data.constBegin(),data.constEnd(),image.begin()+off);
    char* spare=image.data()+off+512;
    for(int i=0;i<4;++i) ecc(data.constData()+i*128,spare+i*3);
    std::fill(spare+12,spare+16,char(0));
}
void setCluster(QByteArray& image, quint32 abs, const QByteArray& data) {
    for(quint32 p=0;p<2;++p) setPage(image,abs*2+p,data.mid(int(p*512),512));
}
void entry(QByteArray& data, int index, quint16 mode, quint32 size, quint32 cluster, const char* name, quint32 dirEntry = 0) {
    const qsizetype o=index*512;
    std::fill(data.begin()+o,data.begin()+o+512,char(0));
    put16(data,o,mode); put32(data,o+4,size); put32(data,o+0x10,cluster); put32(data,o+0x14,dirEntry);
    const QByteArray n(name);
    std::copy(n.constBegin(),n.constEnd(),data.begin()+o+0x40);
}
}

Ps2CardExtract Ps2MemoryCard::readImage(const QString& path)
{
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly)) return {false,{}, {},false,QStringLiteral("Не удалось открыть образ карты памяти")};
    if(file.size()>std::numeric_limits<int>::max()) return {false,{}, {},false,QStringLiteral("Образ карты памяти слишком велик")};
    return readImageBytes(file.readAll());
}

Ps2CardExtract Ps2MemoryCard::readImageBytes(const QByteArray& image)
{
    Ps2CardExtract result;
    try {
        if(image.size()<0x100 || std::memcmp(image.constData(),kSignature,sizeof(kSignature)-1)!=0)
            throw QStringLiteral("Неверная сигнатура карты памяти");
        Card c{image,get16(image,0x28),get16(image,0x2a),get32(image,0x30),get32(image,0x34),get32(image,0x38),0,0,{}};
        if((c.page!=512&&c.page!=1024)||(c.pagesPerCluster!=1&&c.pagesPerCluster!=2)||
           c.page*c.pagesPerCluster!=1024||get16(image,0x2c)!=16)
            throw QStringLiteral("Неподдерживаемая геометрия карты памяти");
        const quint32 spare=c.page==512?16:32;
        c.pageStride=c.page+spare; c.clusterStride=c.pageStride*c.pagesPerCluster;
        if(!c.clusters || c.clusters>image.size()/c.clusterStride || c.alloc>c.clusters ||
           c.allocEnd>c.clusters-c.alloc || !c.allocEnd || get32(image,0x3c)!=0)
            throw QStringLiteral("Повреждена геометрия карты памяти");
        for(int i=0;i<32;++i) c.ifc[i]=get32(image,0x50+i*4);
        for(int i=0;i<32;++i) {
            const quint32 bad=get32(image,0xd0+i*4);
            if(bad!=kEnd && bad>=c.clusters) throw QStringLiteral("Список повреждённых блоков вне образа");
        }
        const auto root=c.entries(0);
        quint32 dir=std::numeric_limits<quint32>::max();
        for(const auto& e:root) if(e.name==QStringLiteral("BESLES-52322") && (e.mode&0x8000) && e.cluster<c.allocEnd) {dir=e.cluster;break;}
        if(dir==std::numeric_limits<quint32>::max()) throw QStringLiteral("Каталог BESLES-52322 не найден");
        bool haveGame=false;
        for(const auto& e:c.entries(dir)) {
            if(e.name==QStringLiteral("gamefile") && e.cluster!=kEnd) {
                result.gameSave=c.readFile(e.cluster,e.size); haveGame=true;
            } else if(e.name==QStringLiteral("BESLES-52322") && e.cluster!=kEnd) {
                result.systemSave=c.readFile(e.cluster,e.size); result.hasSystem=true;
            }
        }
        if(!haveGame) throw QStringLiteral("Файл gamefile не найден");
        const auto game=SaveDataParser::parseGameSave(result.gameSave);
        if(!game.valid) throw game.error;
        if(result.hasSystem && !SaveDataParser::validateSystemSave(result.systemSave,&result.error)) throw result.error;
        result.ok=true; result.error.clear();
    } catch(const QString& error) { result.error=error; }
      catch(...) { result.error=QStringLiteral("Повреждённый образ карты памяти"); }
    return result;
}

QByteArray Ps2MemoryCard::buildImage(const QByteArray& game, const QByteArray& system, QString* error)
{
    auto fail=[error](const QString& e){if(error)*error=e;return QByteArray{};};
    if(!SaveDataParser::parseGameSave(game).valid) return fail(QStringLiteral("Недопустимый gamefile"));
    if(!system.isEmpty()&&!SaveDataParser::validateSystemSave(system,error)) return {};
    QByteArray image(int(kImageSize),char(0xff));
    for(int page=0;page<16384;++page) {
        char* spare=image.data()+page*528+512;
        for(int chunk=0;chunk<4;++chunk) {
            spare[chunk*3]=char(0x77); spare[chunk*3+1]=char(0x7f); spare[chunk*3+2]=char(0x7f);
        }
        std::fill(spare+12,spare+16,char(0));
    }
    QByteArray sb(512,char(0));
    std::copy(kSignature,kSignature+sizeof(kSignature)-1,sb.begin());
    put16(sb,0x28,512); put16(sb,0x2a,2); put16(sb,0x2c,16);
    put16(sb,0x2e,0xff00);
    put32(sb,0x30,8192); put32(sb,0x34,41); put32(sb,0x38,8135); put32(sb,0x3c,0);
    put32(sb,0x40,1023); put32(sb,0x44,1022);
    std::copy_n("1.2.0.0",7,sb.begin()+0x1c);
    for(int i=0;i<32;++i) put32(sb,0x50+i*4,i==0?8:0);
    for(int i=0;i<32;++i) put32(sb,0xd0+i*4,kEnd);
    sb[0x150]=2; sb[0x151]=0x2b;
    setPage(image,0,sb);
    QByteArray indirect(1024,char(0xff));
    for(int i=0;i<32;++i) put32(indirect,i*4,9+i);
    setCluster(image,8,indirect);
    QByteArray fat(8192*4,char(0xff));
    for(int i=0;i<8192;++i) put32(fat,i*4,kFree);
    for(const auto& pair:std::array<std::pair<int,int>,3>{{{0,1},{2,3},{4,5}}}) {
        put32(fat,pair.first*4,kMagic|quint32(pair.second));
        put32(fat,pair.second*4,kEnd);
    }
    if(!system.isEmpty()) put32(fat,6*4,kEnd);
    for(int f=0;f<32;++f) setCluster(image,9+f,fat.mid(f*1024,1024));
    QByteArray root(2048,char(0xff)), sub(2048,char(0xff));
    entry(root,0,0x8427,3,0,"."); entry(root,1,0xa426,0,0,".."); entry(root,2,kGameDir,system.isEmpty()?3:4,2,"BESLES-52322");
    entry(sub,0,kGameDir,0,0,".",2); entry(sub,1,0xa426,3,0,"..");
    entry(sub,2,kGameFile,1296,4,"gamefile");
    if(!system.isEmpty()) entry(sub,3,kGameFile,128,6,"BESLES-52322");
    setCluster(image,41,root); setCluster(image,42,root.mid(1024,1024));
    setCluster(image,43,sub); setCluster(image,44,sub.mid(1024,1024));
    setCluster(image,45,game.left(1024).leftJustified(1024,char(0xff)));
    setCluster(image,46,game.mid(1024).leftJustified(1024,char(0xff)));
    if(!system.isEmpty()) setCluster(image,47,system.leftJustified(1024,char(0xff)));
    if(error) error->clear();
    return image;
}
}
