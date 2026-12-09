    // TORNADJ_DEADKEYS_V3: composición de teclas muertas sin método de entrada (´ ` ^ ~ ¨ + letra).
    // Ojo: libX11 devuelve para la tecla muerta su signo suelto («´»): hay que tragárselo, no escribirlo.
    {
        static KeySym pendingDead = 0;
        // algunos sistemas dan la tilde y la diéresis como signos normales (acute 0xb4, diaeresis 0xa8) en vez
        // de teclas muertas: en español casi nunca se escriben sueltas, así que se tratan igual («´ + espacio» = ´)
        const KeySym deadSym = sym == 0xb4 ? (KeySym) 0xfe51 : sym == 0xa8 ? (KeySym) 0xfe57 : sym;
        if (deadSym >= 0xfe50 && deadSym <= 0xfe57)
        {
            sym = deadSym;
            pendingDead = sym;   // no escribe nada: espera la letra siguiente
            utf8[0] = 0;
            unicodeChar = 0;
        }
        // con el idioma del sistema sin UTF-8, libX11 da Latin-1 («ñ» = 0xF1) y se leía como un carácter roto
        if (unicodeChar == 0xfffd && sym >= 0xa0 && sym <= 0xff)
        {
            unicodeChar = (juce_wchar) sym;
            keyCode = (int) sym;
        }
        if (deadSym >= 0xfe50 && deadSym <= 0xfe57) {}
        else if (pendingDead != 0 && utf8[0] != 0 && unicodeChar >= 0x20)
        {
            const auto dead = pendingDead;
            pendingDead = 0;
            const char* bases = "aeiouAEIOUnNcCyY ";
            const char* table = nullptr;
            switch (dead)
            {
                case 0xfe51: table = "\xc3\xa1\xc3\xa9\xc3\xad\xc3\xb3\xc3\xba\xc3\x81\xc3\x89\xc3\x8d\xc3\x93\xc3\x9a\xc5\x84\xc5\x83\xc4\x87\xc4\x86\xc3\xbd\xc3\x9d\xc2\xb4"; break;   // agudo
                case 0xfe50: table = "\xc3\xa0\xc3\xa8\xc3\xac\xc3\xb2\xc3\xb9\xc3\x80\xc3\x88\xc3\x8c\xc3\x92\xc3\x99nNcCyY`"; break;                                   // grave
                case 0xfe52: table = "\xc3\xa2\xc3\xaa\xc3\xae\xc3\xb4\xc3\xbb\xc3\x82\xc3\x8a\xc3\x8e\xc3\x94\xc3\x9bnNcCyY^"; break;                                   // circunflejo
                case 0xfe53: table = "\xc3\xa3" "e" "i" "\xc3\xb5" "u" "\xc3\x83" "EI" "\xc3\x95" "U" "\xc3\xb1\xc3\x91" "cCyY~"; break;                              // tilde (ñ, ã, õ)
                case 0xfe57: table = "\xc3\xa4\xc3\xab\xc3\xaf\xc3\xb6\xc3\xbc\xc3\x84\xc3\x8b\xc3\x8f\xc3\x96\xc3\x9cnNcC\xc3\xbf" "Y" "\xc2\xa8"; break;             // diéresis
                default: break;
            }
            if (table != nullptr)
            {
                const String composed = String (CharPointer_UTF8 (table));
                for (int i = 0; bases[i] != 0 && i < composed.length(); ++i)
                    if ((juce_wchar) (unsigned char) bases[i] == unicodeChar)
                    {
                        unicodeChar = composed[i];
                        keyCode = (int) unicodeChar;
                        break;
                    }
            }
        }
    }

