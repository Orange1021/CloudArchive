CC=gcc
CXX=g++

CPPFLAGS=-I./include \
	-I/usr/include/fastdfs \
	-I/usr/include/fastcommon \
	-I/usr/local/include/hiredis/ \
	-I/usr/include/mysql/ \
	-I/usr/local/include

CFLAGS=-Wall
CXXFLAGS=-Wall -std=c++17 -Wno-write-strings

LIBS=-lfdfsclient -lfastcommon -lhiredis -lfcgi -lm -lmysqlclient
AI_LIBS=-lfaiss -lcurl -lopenblas -lgomp -lpthread -L/usr/local/lib

COMMON_PATH=common
CGI_SRC_PATH=src_cgi
CGI_BIN_PATH=bin_cgi

COMMON_OBJS= \
	$(COMMON_PATH)/base64.o \
	$(COMMON_PATH)/cfg.o \
	$(COMMON_PATH)/cJSON.o \
	$(COMMON_PATH)/deal_mysql.o \
	$(COMMON_PATH)/des.o \
	$(COMMON_PATH)/fdfs_api.o \
	$(COMMON_PATH)/make_log.o \
	$(COMMON_PATH)/md5.o \
	$(COMMON_PATH)/redis_op.o \
	$(COMMON_PATH)/util_cgi.o

AUTH_BIN=$(CGI_BIN_PATH)/auth
FILE_BIN=$(CGI_BIN_PATH)/file
SHARE_BIN=$(CGI_BIN_PATH)/share
AI_BIN=$(CGI_BIN_PATH)/ai

TARGETS=$(AUTH_BIN) $(FILE_BIN) $(SHARE_BIN) $(AI_BIN)

all: $(TARGETS)

$(CGI_BIN_PATH):
	mkdir -p $(CGI_BIN_PATH)

$(AUTH_BIN): $(CGI_SRC_PATH)/auth_cgi.o $(COMMON_OBJS) | $(CGI_BIN_PATH)
	$(CC) $^ -o $@ $(LIBS)

$(FILE_BIN): $(CGI_SRC_PATH)/file_cgi.o $(COMMON_OBJS) | $(CGI_BIN_PATH)
	$(CC) $^ -o $@ $(LIBS)

$(SHARE_BIN): $(CGI_SRC_PATH)/share_cgi.o $(COMMON_OBJS) | $(CGI_BIN_PATH)
	$(CC) $^ -o $@ $(LIBS)

$(AI_BIN): $(CGI_SRC_PATH)/ai_cgi.o $(COMMON_PATH)/dashscope_api.o $(COMMON_PATH)/faiss_wrapper.o $(COMMON_OBJS) | $(CGI_BIN_PATH)
	$(CXX) $^ -o $@ $(LIBS) $(AI_LIBS)

%.o: %.c
	$(CC) -c $< -o $@ $(CPPFLAGS) $(CFLAGS)

$(CGI_SRC_PATH)/ai_cgi.o: $(CGI_SRC_PATH)/ai_cgi.cpp
	$(CXX) -c $< -o $@ $(CPPFLAGS) $(CXXFLAGS)

$(COMMON_PATH)/dashscope_api.o: $(COMMON_PATH)/dashscope_api.cpp
	$(CXX) -c $< -o $@ $(CPPFLAGS) $(CXXFLAGS)

$(COMMON_PATH)/faiss_wrapper.o: $(COMMON_PATH)/faiss_wrapper.cpp
	$(CXX) -c $< -o $@ $(CPPFLAGS) $(CXXFLAGS)

clean:
	-rm -rf $(TARGETS) $(CGI_SRC_PATH)/*.o $(COMMON_PATH)/*.o

.PHONY: all clean
