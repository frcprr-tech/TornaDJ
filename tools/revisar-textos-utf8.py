import re,sys,os
# Busca literales con caracteres no ASCII usados donde JUCE los convertiría como ASCII (mojibake):
# argumento directo o primer operando de «+», fuera de T(), U(), fromUTF8(), std::cout << y arrays de const char*.
root=sys.argv[1]
lit=re.compile(r'"(?:\\.|[^"\\])*"')
for dp,_,fs in os.walk(root):
    for f in fs:
        if not f.endswith(('.cpp','.h')): continue
        p=os.path.join(dp,f); s=open(p,encoding='utf-8',errors='replace').read()
        # quitar comentarios // y /* */
        s2=re.sub(r'//[^\n]*',lambda m:' '*len(m.group(0)),s)
        s2=re.sub(r'/\*.*?\*/',lambda m:re.sub(r'[^\n]',' ',m.group(0)),s2,flags=re.S)
        for m in lit.finditer(s2):
            t=m.group(0)
            if all(ord(c)<128 for c in t): continue
            # retroceder sobre literales concatenados previos y espacios
            i=m.start()-1
            while True:
                while i>=0 and s2[i] in ' \t\r\n': i-=1
                if i>=0 and s2[i]=='"':
                    j=s2.rfind('"',0,i)
                    while j>0 and s2[j-1]=='\\': j=s2.rfind('"',0,j-1)
                    i=j-1; continue
                break
            before=s2[max(0,i-40):i+1]
            if re.search(r'(\bT|\bU|fromUTF8|TRANS|CharPointer_UTF8|u8)\s*\($',before): continue
            if re.search(r'<<$',before.rstrip()): continue
            if re.search(r'\+=$',before.rstrip()) : continue
            if re.search(r'\+$',before.rstrip()): continue   # operando derecho: JUCE lo trata como UTF-8
            # dentro de un array de const char* / pares: se revisa aparte
            line=s.count('\n',0,m.start())+1
            ctx=s2[max(0,i-60):i+1].replace('\n',' ')
            print(f"{p}:{line}: …{ctx[-50:]} {t[:50]}")
