#pragma once

#define FF_CHECK_RET(exp) { if(!(exp)) return; }
#define FF_CHECK_RET_VAL(exp, val) { if(!(exp)) return (val); }
#define FF_CHECK_HR_RET(exp) { if(FAILED(exp)) return; }
#define FF_CHECK_HR_RET_VAL(exp, val) { if(FAILED(exp)) return (val); }
