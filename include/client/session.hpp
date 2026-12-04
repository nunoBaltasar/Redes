#ifndef SESSION_HPP
#define SESSION_HPP

#include <string>

// Sessão local: UID e password (o LOU, UNR, PUB e REM voltam a enviá-la)
class User{
    private:
        std::string pw;
        std::string uid;
        bool        isLIN;
    public:
        User(){ isLIN = false; }

        void setPW(std::string p)  { pw  = p; }
        void setUID(std::string u) { uid = u; }
        void setLIN()              { isLIN = true;  }
        void setLOUT()             { isLIN = false; }

        std::string getPW()  const { return pw;  }
        std::string getUID() const { return uid; }
        bool getLIN()        const { return isLIN; }
};

#endif
