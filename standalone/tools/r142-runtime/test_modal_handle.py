"""R142F.4 historical modal handle guard, superseded by R142F.5 no-modal UI."""
from pathlib import Path
root=Path(__file__).resolve().parents[2]
s=(root/'src/VivifyMapSettings.cpp').read_text()
assert 'CreateModal(' not in s and 'SafePtrUnity<BSML::ModalView>' not in s
assert 'PresentViewController(' in s and 'DismissViewController(' in s
assert 'DisposePrompt();' in s and 'if(p.view && p.view->get_isActivated())return;' in s
print('R142F.4 invalid modal handle assignment cannot recur: no modal is used')
