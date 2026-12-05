import pefile,sys
for f in [r"cms-ng\libapp-common.dll",r"cms-ng\libcmscp.dll"]:
    pe=pefile.PE(f,fast_load=True)
    pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY['IMAGE_DIRECTORY_ENTRY_EXPORT']])
    ex=[e.name.decode() for e in getattr(pe,'DIRECTORY_ENTRY_EXPORT',[]).symbols if e.name] if hasattr(pe,'DIRECTORY_ENTRY_EXPORT') else []
    print("==",f,"exports:",len(ex))
    hits=[n for n in ex if any(k in n.lower() for k in ['lock','key','mouse','input','km','hook','suspend','exit','state'])]
    for n in hits[:80]: print("  ",n)
