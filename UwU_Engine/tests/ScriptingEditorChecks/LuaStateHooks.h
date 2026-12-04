struct lua_State;
void observed_open(struct lua_State*);
void observed_close(struct lua_State*);
#define luai_userstateopen(L) observed_open(L)
#define luai_userstateclose(L) observed_close(L)
