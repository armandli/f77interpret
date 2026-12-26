C     An alarm while READ waits for standard input
      EXTERNAL H
      COMMON K
      CALL ALARM(1, H)
      READ *, I
      PRINT *, 'NOT REACHED'
      END
      SUBROUTINE H
      PRINT *, 'TIMEOUT'
      STOP 4
      END
