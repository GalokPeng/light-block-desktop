// OCR returns line-delimited words with pixel bounds. Keep a character-to-word
// map so spaced digits and punctuation split into several words stay covered.
struct Candidate { QString caption; QRect bounds; };
inline QList<Candidate> privateBoxes(QString const& words,QSize scanned,QSize original){
    QList<Candidate> results;
    if(scanned.isEmpty()||original.isEmpty())return results;
    static QRegularExpression re(R"((?<!\d)(?:\+?86[-.]?)?1[3-9]\d[-.]?\d{4}[-.]?\d{4}(?!\d)|[a-zA-Z0-9._%+-]{1,64}@[a-zA-Z0-9.-]{1,200}\.[a-zA-Z]{2,24}|(?<!\d)\d{17}[\dXx](?!\d))");
    for(auto const& line:words.split("\n\n",Qt::SkipEmptyParts)){
        QString text;QList<QRect> mapping;
        for(auto const& word:line.split('\n',Qt::SkipEmptyParts)){
            auto columns=word.split('\t');if(columns.size()!=5)continue;
            int l=columns[0].toInt(),top=columns[1].toInt(),r=columns[2].toInt(),bottom=columns[3].toInt();
            auto box=QRect(l,top,r-l,bottom-top).intersected(QRect(QPoint(),scanned));if(!box.isValid())continue;
            for(auto ch:columns[4].normalized(QString::NormalizationForm_KC)){
                if(ch.isSpace())continue;text+=ch;mapping.append(box);
            }
        }
        auto matches=re.globalMatch(text);
        while(matches.hasNext()){
            auto m=matches.next();QRect box;
            for(auto i=m.capturedStart();i<m.capturedEnd();++i)box=box.united(mapping[i]);
            int pad=std::max(3,box.height()/6);box=box.adjusted(-pad,-pad,pad,pad).intersected(QRect(QPoint(),scanned));
            auto scale=[](int v,int from,int to,bool up){return int((qint64(v)*to+(up?from-1:0))/from);};
            int x=scale(box.x(),scanned.width(),original.width(),false),y=scale(box.y(),scanned.height(),original.height(),false);
            int r=scale(box.right()+1,scanned.width(),original.width(),true),b=scale(box.bottom()+1,scanned.height(),original.height(),true);
            QString value=m.captured();
            auto type=value.contains('@')?tr("邮箱","Email"):value.size()==18?tr("证件号","ID"):tr("手机","Phone");
            results.append({type+"  ·  "+value.left(2)+"••••"+value.right(3)+tr("    纵坐标 %1","    y %1").arg(y+1),QRect(x,y,r-x,b-y)});
        }
    }
    return results;
}
