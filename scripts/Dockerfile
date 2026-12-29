FROM ubuntu:22.04
COPY install_linux_tools.sh install_qt.sh /scripts/
RUN /scripts/install_linux_tools.sh && rm -rf /var/lib/apt/lists/*
RUN /scripts/install_qt.sh /opt/Qt
