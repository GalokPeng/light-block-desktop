// OCR returns line-delimited words with pixel bounds. Keep a character-to-word
// map so spaced digits and punctuation split into several words stay covered.
struct Candidate { QString caption; QRect bounds; };
inline QList<Candidate> privateBoxes(QString const& words,QSize scanned,QSize original){
    QList<Candidate> results;
    if(scanned.isEmpty()||original.isEmpty())return results;
    auto append=[&](QString type,QRect box){
        if(results.size()>=256||!box.isValid())return;
        int pad=std::max(3,box.height()/6);box=box.adjusted(-pad,-pad,pad,pad).intersected(QRect(QPoint(),scanned));
        auto scale=[](int v,int from,int to,bool up){return int((qint64(v)*to+(up?from-1:0))/from);};
        int x=scale(box.x(),scanned.width(),original.width(),false),y=scale(box.y(),scanned.height(),original.height(),false);
        int r=scale(box.right()+1,scanned.width(),original.width(),true),b=scale(box.bottom()+1,scanned.height(),original.height(),true);
        QRect area(x,y,r-x,b-y);
        for(auto const& old:results)if(old.bounds==area)return;
        results.append({type+tr("    纵坐标 %1","    y %1").arg(y+1),area});
    };
    static QRegularExpression re(R"((?<url>(?i:https?://|www\.)[a-zA-Z0-9\[\]]+[a-zA-Z0-9./_~:?#@!$&'()*+,=%;\[\]-]{0,2048})|(?<ip>(?<![\d.])(?:(?:25[0-5]|2[0-4]\d|1\d\d|[1-9]?\d)\.){3}(?:25[0-5]|2[0-4]\d|1\d\d|[1-9]?\d)(?!\d|\.\d))|(?<!\d)(?:\+?86[-.]?)?1[3-9]\d[-.]?\d{4}[-.]?\d{4}(?!\d)|[a-zA-Z0-9._%+-]{1,64}@[a-zA-Z0-9.-]{1,200}\.[a-zA-Z]{2,24}|(?<!\d)\d{17}[\dXx](?!\d))");
    for(auto const& line:words.split("\n\n",Qt::SkipEmptyParts)){
        if(results.size()>=256)break;
        if(line.startsWith("QR\t")){
            auto cols=line.split('\t');if(cols.size()!=5)continue;
            int l=cols[1].toInt(),t=cols[2].toInt(),r=cols[3].toInt(),b=cols[4].toInt();
            if(l>=0&&t>=0&&r<=scanned.width()&&b<=scanned.height()&&r>l&&b>t)
                append(tr("二维码","QR code"),QRect(l,t,r-l,b-t));
            continue;
        }
        QString text;QList<QRect> mapping;
        for(auto const& word:line.split('\n',Qt::SkipEmptyParts)){
            auto columns=word.split('\t');if(columns.size()!=5)continue;
            int l=columns[0].toInt(),top=columns[1].toInt(),r=columns[2].toInt(),bottom=columns[3].toInt();
            if(l<0||top<0||r<=l||bottom<=top)continue;
            auto box=QRect(l,top,r-l,bottom-top).intersected(QRect(QPoint(),scanned));if(!box.isValid())continue;
            for(auto ch:columns[4].normalized(QString::NormalizationForm_KC)){
                if(ch.isSpace())continue;text+=ch;mapping.append(box);
            }
        }
        auto matches=re.globalMatch(text);
        while(matches.hasNext()){
            auto m=matches.next();QRect box;
            for(auto i=m.capturedStart();i<m.capturedEnd();++i)box=box.united(mapping[i]);
            auto value=m.captured();
            auto type=m.capturedStart("url")>=0?tr("网址","URL"):m.capturedStart("ip")>=0?tr("IP 地址","IP address"):
                value.contains('@')?tr("邮箱","Email"):value.size()==18?tr("证件号","ID"):tr("手机","Phone");
            append(type,box);
        }
    }
    return results;
}
