C     Standard output that is redirected (cli_seek_output): the values go to
C     the error stream
      CHARACTER*8 P
      PRINT *, 123
      K = FTELL(6)
      CALL FLUSH(6)
      INQUIRE (6, POSITION=P)
      WRITE (0, *) K, FTELL(6), ' ', P
      CALL FSEEK(6, 2, 0, I)
      PRINT *, 4
      K = FTELL(6)
      CALL FLUSH(6)
      WRITE (0, *) I, K, FTELL(6)
      BACKSPACE (6, IOSTAT=I)
      REWIND (6, IOSTAT=J)
      PRINT *, 5
      PRINT *, 6
      CALL FSEEK(6, 13, 0)
      ENDFILE (6, IOSTAT=K)
      WRITE (0, *) I, J, K
      END
